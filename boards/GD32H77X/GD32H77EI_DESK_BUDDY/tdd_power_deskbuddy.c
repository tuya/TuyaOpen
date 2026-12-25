/**
 * @file tdd_power_deskbuddy.c
 * @brief Desk Buddy board-level power backend.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#include "tdd_power_deskbuddy.h"

#include <stdbool.h>
#include <string.h>

#include "tal_log.h"
#include "tal_memory.h"
#include "tal_mutex.h"
#include "tal_sw_timer.h"
#include "tal_system.h"
#include "tdl_power_driver.h"
#include "tkl_adc.h"
#include "tkl_gpio.h"
#include "private/tdd_power_estimator.h"

typedef struct {
    TDD_POWER_DESKBUDDY_CFG_T cfg;
    MUTEX_HANDLE lock;
    TIMER_ID timer;
    bool monitoring;
    uint32_t sampled_at;
    db_battery_t estimate;
    TDL_POWER_BATTERY_STATUS_T status;
    uint32_t filtered_mv;
    uint32_t last_log_ms;
    uint16_t vref_cal;
    bool vref_ready;
    TUYA_GPIO_LEVEL_E last_stat;
} DESK_BUDDY_POWER_CTX_T;

/* GD32H77Exx datasheet, table 4-45. ADC0 and ADC2 share VREFP (M_3V3).
 * This board reads 0xF5CF at the calibration address, with a 12-bit code
 * of 1487 at 3.3 V. Reject codes outside the 1.18-1.22 V trim range. */
#define VREFINT_CAL_ADDR 0x1FF0F7D0UL
#define VREFINT_CHANNEL  21U
#define ADC_FULL_SCALE   4095U

static uint16_t __vref_cal_code(uint16_t word)
{
    uint16_t code = word & ADC_FULL_SCALE;
    return (code >= 1459U && code <= 1515U) ? code : 0U;
}

static uint32_t __reference_mv(uint16_t cal, uint32_t raw, uint32_t fallback)
{
    if (cal == 0U || raw == 0U || raw > ADC_FULL_SCALE) {
        return fallback;
    }
    uint32_t mv = (3300U * cal + raw / 2U) / raw;
    return (mv >= 2000U && mv <= 3600U) ? mv : fallback;
}

static OPERATE_RET __measure_voltage(DESK_BUDDY_POWER_CTX_T *ctx, bool stat_changed, uint32_t *mv)
{
    uint32_t sum_raw = 0U;
    uint32_t sum_ref = 0U;
    uint8_t ref_count = 0U;
    uint8_t got = 0U;
    uint8_t samples;

    if (ctx == NULL || mv == NULL) {
        return OPRT_INVALID_PARM;
    }

#if defined(ENABLE_POWER_ADC_DIAGNOSTICS) && ENABLE_POWER_ADC_DIAGNOSTICS
    TDL_POWER_ADC_DIAGNOSTICS_T *adc = &ctx->status.adc;
    *adc = (TDL_POWER_ADC_DIAGNOSTICS_T){0};
#endif
    samples = ctx->cfg.samples ? ctx->cfg.samples : 1U;
    for (uint8_t i = 0; i < samples; i++) {
        int32_t raw;
        if (tkl_adc_read_data(ctx->cfg.adc_num, &raw, 1U) != OPRT_OK ||
            raw <= 0 || raw > (int32_t)ADC_FULL_SCALE) {
            continue;
        }
#if defined(ENABLE_POWER_ADC_DIAGNOSTICS) && ENABLE_POWER_ADC_DIAGNOSTICS
        if (adc->raw_count < sizeof(adc->raw) / sizeof(adc->raw[0])) {
            adc->raw[adc->raw_count++] = (uint32_t)raw;
        }
#endif
        sum_raw += (uint32_t)raw;
        got++;
        if (ctx->vref_ready && tkl_adc_read_data(TUYA_ADC_NUM_0, &raw, 1U) == OPRT_OK &&
            raw > 0 && raw <= (int32_t)ADC_FULL_SCALE) {
            sum_ref += (uint32_t)raw;
            ref_count++;
        }
    }
    if (got == 0U) {
        return OPRT_COM_ERROR;
    }

    uint32_t ref_raw = ref_count ? (sum_ref + ref_count / 2U) / ref_count : 0U;
    uint32_t ref_mv = __reference_mv(ctx->vref_cal, ref_raw, tkl_adc_ref_voltage_get(ctx->cfg.adc_num));
    uint32_t inst_mv = (uint32_t)((float)sum_raw * ctx->cfg.divider_ratio * ref_mv /
                                  (got * ADC_FULL_SCALE) + 0.5f);
#if defined(ENABLE_POWER_ADC_DIAGNOSTICS) && ENABLE_POWER_ADC_DIAGNOSTICS
    adc->input_mv = (uint32_t)((float)sum_raw * ref_mv / (got * ADC_FULL_SCALE) + 0.5f);
    adc->reference_mv = ref_mv;
    adc->instant_mv = inst_mv;
#endif
    uint32_t now = (uint32_t)tal_system_get_millisecond();
    if (ctx->filtered_mv == 0U || now - ctx->last_log_ms >= 10000U) {
        PR_DEBUG("[POWER] PF6=%u VREFINT=%u cal=%u VREFP=%u mV VDD=%u mV",
                 (unsigned)(sum_raw / got), (unsigned)ref_raw, (unsigned)ctx->vref_cal,
                 (unsigned)ref_mv, (unsigned)inst_mv);
        ctx->last_log_ms = now;
    }
    if (stat_changed || ctx->filtered_mv == 0U || inst_mv >= DESK_BUDDY_EXTERNAL_MV ||
        ctx->filtered_mv >= DESK_BUDDY_EXTERNAL_MV) {
        ctx->filtered_mv = inst_mv;
    } else {
        ctx->filtered_mv = (ctx->filtered_mv * 7U + inst_mv + 4U) / 8U;
    }
    *mv = ctx->filtered_mv;
    return OPRT_OK;
}

static OPERATE_RET __power_charger_get_state(TDD_POWER_DEV_HANDLE_T handle,
                                              TDL_CHG_STATE_E *state)
{
    DESK_BUDDY_POWER_CTX_T *ctx = (DESK_BUDDY_POWER_CTX_T *)handle;
    TUYA_GPIO_LEVEL_E level;

    if (ctx == NULL || state == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (tkl_gpio_read(ctx->cfg.charge_pin, &level) != OPRT_OK) {
        return OPRT_COM_ERROR;
    }
    *state = level == ctx->cfg.charge_active ? TDL_CHG_CHARGING : TDL_CHG_DISCHARGE;
    return OPRT_OK;
}

/* One GPIO read and one ADC window per sample. Only the sampler updates
 * history. The direct charger getter remains available for shutdown checks. */
static void __sample_locked(DESK_BUDDY_POWER_CTX_T *ctx)
{
    TUYA_GPIO_LEVEL_E stat;
    bool valid = tkl_gpio_read(ctx->cfg.charge_pin, &stat) == OPRT_OK;
    bool active = valid && stat == ctx->cfg.charge_active;
    bool changed = valid && stat != ctx->last_stat;
    if (valid) ctx->last_stat = stat;

    uint32_t mv = 0;
    if (__measure_voltage(ctx, changed, &mv) != OPRT_OK) mv = 0;
    db_battery_sample(&ctx->estimate, valid, active, mv, DESK_BUDDY_EXTERNAL_MV);
    if (ctx->status.supply != ctx->estimate.source || ctx->status.level != ctx->estimate.band) {
        static const char *const sources[] = {
            [TDL_POWER_SUPPLY_UNKNOWN] = "unknown",
            [TDL_POWER_SUPPLY_CHARGING] = "charging",
            [TDL_POWER_SUPPLY_EXTERNAL_LIKELY] = "usb-likely",
            [TDL_POWER_SUPPLY_BATTERY_LIKELY] = "battery-likely",
        };
        PR_DEBUG("[POWER] VDD=%u mV PE4=%d source=%s level=%u", (unsigned)mv,
                 valid ? (int)!active : -1, sources[ctx->estimate.source], (unsigned)ctx->estimate.band);
    }
    ctx->status = (TDL_POWER_BATTERY_STATUS_T){
#if defined(ENABLE_POWER_ADC_DIAGNOSTICS) && ENABLE_POWER_ADC_DIAGNOSTICS
        .adc = ctx->status.adc,
#endif
        .sample_id = ctx->status.sample_id + 1U,
        .voltage_mv = mv,
        .charger_valid = valid,
        .charger_active = active,
        .supply = ctx->estimate.source,
        .level = ctx->estimate.band,
    };
    ctx->sampled_at = (uint32_t)tal_system_get_millisecond();
}

static void __sample_timer(TIMER_ID timer, void *arg)
{
    (void)timer;
    DESK_BUDDY_POWER_CTX_T *ctx = arg;
    if (tal_mutex_lock(ctx->lock) != OPRT_OK) return;
    __sample_locked(ctx);
    tal_mutex_unlock(ctx->lock);
}

/* Start on demand so applications that only register hardware (e.g. FS
 * diagnostics) don't start a periodic sampler. Lifetime matches the device. */
static void __start_monitor_locked(DESK_BUDDY_POWER_CTX_T *ctx)
{
    ctx->monitoring = true;
    __sample_locked(ctx);
    TIMER_ID timer = NULL;
    OPERATE_RET rt = tal_sw_timer_init();
    if (rt == OPRT_OK) rt = tal_sw_timer_create(__sample_timer, ctx, &timer);
    if (rt == OPRT_OK) rt = tal_sw_timer_start(timer, DB_SAMPLE_MS, TAL_TIMER_CYCLE);
    if (rt == OPRT_OK) {
        ctx->timer = timer;
    } else {
        if (timer) tal_sw_timer_delete(timer);
        PR_WARN("[POWER] Sampling timer unavailable (%d), using rate-limited reads", rt);
    }
}

static OPERATE_RET __power_battery_get_status(TDD_POWER_DEV_HANDLE_T handle, TDL_POWER_BATTERY_STATUS_T *out)
{
    DESK_BUDDY_POWER_CTX_T *ctx = handle;
    if (!ctx || !out) return OPRT_INVALID_PARM;
    OPERATE_RET rt = tal_mutex_lock(ctx->lock);
    if (rt != OPRT_OK) return rt;
    if (!ctx->monitoring) {
        __start_monitor_locked(ctx);
    } else if (!ctx->timer && (uint32_t)tal_system_get_millisecond() - ctx->sampled_at >= DB_SAMPLE_MS) {
        __sample_locked(ctx);
    }
    *out = ctx->status;
    tal_mutex_unlock(ctx->lock);
    return OPRT_OK;
}

static OPERATE_RET __power_battery_get_voltage(TDD_POWER_DEV_HANDLE_T handle, uint32_t *mv)
{
    TDL_POWER_BATTERY_STATUS_T status;
    if (!mv) return OPRT_INVALID_PARM;
    OPERATE_RET rt = __power_battery_get_status(handle, &status);
    if (rt != OPRT_OK) return rt;
    if (!status.voltage_mv) return OPRT_COM_ERROR;
    *mv = status.voltage_mv;
    return OPRT_OK;
}

static OPERATE_RET __power_domain_set(TDD_POWER_DEV_HANDLE_T handle,
                                      TDL_POWER_DOMAIN_E domain, BOOL_T on)
{
    DESK_BUDDY_POWER_CTX_T *ctx = (DESK_BUDDY_POWER_CTX_T *)handle;

    if (ctx == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (domain != TDL_PWR_DOMAIN_MAIN || ctx->cfg.power_hold_pin >= TUYA_GPIO_NUM_MAX) {
        return OPRT_NOT_SUPPORTED;
    }
    return tkl_gpio_write(ctx->cfg.power_hold_pin,
                          on ? ctx->cfg.power_hold_on_level : ctx->cfg.power_hold_off_level);
}

OPERATE_RET tdd_power_deskbuddy_register(const char *name,
                                         const TDD_POWER_DESKBUDDY_CFG_T *cfg)
{
    DESK_BUDDY_POWER_CTX_T *ctx;
    TDL_POWER_INTFS_T intfs = {0};
    TUYA_ADC_BASE_CFG_T adc_cfg = {0};
    TUYA_GPIO_BASE_CFG_T charge_cfg = {
        .mode = TUYA_GPIO_PULLUP,
        .direct = TUYA_GPIO_INPUT,
        .level = TUYA_GPIO_LEVEL_NONE,
    };
    OPERATE_RET rt;

    if (name == NULL || cfg == NULL || cfg->divider_ratio <= 0.0f) {
        return OPRT_INVALID_PARM;
    }

    ctx = (DESK_BUDDY_POWER_CTX_T *)tal_malloc(sizeof(*ctx));
    if (ctx == NULL) {
        return OPRT_MALLOC_FAILED;
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->cfg = *cfg;
    rt = tal_mutex_create_init(&ctx->lock);
    if (rt != OPRT_OK) {
        tal_free(ctx);
        return rt;
    }

    adc_cfg.ch_list.data = 1U << ctx->cfg.adc_ch;
    adc_cfg.ch_nums = 1U;
    adc_cfg.width = 12U;
    adc_cfg.type = TUYA_ADC_EXTERNAL_SAMPLE_VOL;
    adc_cfg.mode = TUYA_ADC_SINGLE;
    adc_cfg.conv_cnt = 1U;
    adc_cfg.ref_vol = ctx->cfg.ref_mv ? ctx->cfg.ref_mv : 3300U;

    rt = tkl_adc_init(ctx->cfg.adc_num, &adc_cfg);
    if (rt != OPRT_OK) {
        tal_mutex_release(ctx->lock);
        tal_free(ctx);
        return rt;
    }
    rt = tkl_gpio_init(ctx->cfg.charge_pin, &charge_cfg);
    if (rt != OPRT_OK) {
        tkl_adc_deinit(ctx->cfg.adc_num);
        tal_mutex_release(ctx->lock);
        tal_free(ctx);
        return rt;
    }

    ctx->vref_cal = __vref_cal_code(*(const volatile uint16_t *)VREFINT_CAL_ADDR);
    adc_cfg.ch_list.data = 1U << VREFINT_CHANNEL;
    adc_cfg.type = TUYA_ADC_INNER_SAMPLE_VOL;
    if (ctx->vref_cal && tkl_adc_width_get(TUYA_ADC_NUM_0) == 0U &&
        tkl_adc_width_get(TUYA_ADC_NUM_1) == 0U) {
        ctx->vref_ready = tkl_adc_init(TUYA_ADC_NUM_0, &adc_cfg) == OPRT_OK;
    }
    if (!ctx->vref_ready) {
        PR_WARN("[POWER] VREFINT unavailable, using configured ADC reference");
    }

    intfs.battery_get_status = __power_battery_get_status;
    intfs.battery_get_voltage = __power_battery_get_voltage;
    intfs.charger_get_state = __power_charger_get_state;
    if (ctx->cfg.power_hold_pin < TUYA_GPIO_NUM_MAX) {
        intfs.domain_set = __power_domain_set;
    }
    rt = tdl_power_register(name, &intfs, &ctx->cfg.info, ctx);
    if (rt != OPRT_OK) {
        if (ctx->vref_ready) tkl_adc_deinit(TUYA_ADC_NUM_0);
        tal_mutex_release(ctx->lock);
        tal_free(ctx);
    }
    return rt;
}
