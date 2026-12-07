/**
 * @file tdd_power_deskbuddy.c
 * @brief Desk Buddy board-level power backend.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#include "tdd_power_deskbuddy.h"

#include <string.h>

#include "tal_api.h"
#include "tdl_power_driver.h"
#include "tkl_adc.h"
#include "tkl_gpio.h"

typedef struct {
    TDD_POWER_DESKBUDDY_CFG_T cfg;
    uint32_t filtered_mv;
} DESK_BUDDY_POWER_CTX_T;

static OPERATE_RET __power_battery_get_voltage(TDD_POWER_DEV_HANDLE_T handle, uint32_t *mv)
{
    DESK_BUDDY_POWER_CTX_T *ctx = (DESK_BUDDY_POWER_CTX_T *)handle;
    uint32_t sum_mv = 0U;
    uint8_t got = 0U;
    uint8_t samples;

    if (ctx == NULL || mv == NULL) {
        return OPRT_INVALID_PARM;
    }

    samples = ctx->cfg.samples ? ctx->cfg.samples : 1U;
    for (uint8_t i = 0; i < samples; i++) {
        int32_t sample_mv = 0;
        if (tkl_adc_read_voltage(ctx->cfg.adc_num, &sample_mv, 1U) == OPRT_OK) {
            sum_mv += (uint32_t)sample_mv;
            got++;
        }
    }
    if (got == 0U) {
        return OPRT_COM_ERROR;
    }

    uint32_t inst_mv = (uint32_t)(((float)sum_mv / (float)got) * ctx->cfg.divider_ratio + 0.5f);
    if (ctx->filtered_mv == 0U) {
        ctx->filtered_mv = inst_mv;
    } else {
        ctx->filtered_mv = (ctx->filtered_mv * 7U + inst_mv) / 8U;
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

    adc_cfg.ch_list.data = 1U << ctx->cfg.adc_ch;
    adc_cfg.ch_nums = 1U;
    adc_cfg.width = 12U;
    adc_cfg.type = TUYA_ADC_EXTERNAL_SAMPLE_VOL;
    adc_cfg.mode = TUYA_ADC_SINGLE;
    adc_cfg.conv_cnt = 1U;
    adc_cfg.ref_vol = ctx->cfg.ref_mv ? ctx->cfg.ref_mv : 3300U;

    rt = tkl_adc_init(ctx->cfg.adc_num, &adc_cfg);
    if (rt != OPRT_OK) {
        tal_free(ctx);
        return rt;
    }
    rt = tkl_gpio_init(ctx->cfg.charge_pin, &charge_cfg);
    if (rt != OPRT_OK) {
        tal_free(ctx);
        return rt;
    }

    intfs.battery_get_voltage = __power_battery_get_voltage;
    intfs.charger_get_state = __power_charger_get_state;
    rt = tdl_power_register(name, &intfs, &ctx->cfg.info, ctx);
    if (rt != OPRT_OK) {
        tal_free(ctx);
    }
    return rt;
}
