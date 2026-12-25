/* Exercise the real TDL dispatch and private TDD sampler without touching MCU trim memory. */
#include <assert.h>
#include <stdlib.h>
#include "tdl_power_manage.h"
#include "../tdd_power_deskbuddy.c"

static unsigned adc_reads, stat_reads, locked;
static uint32_t now;
static int32_t adc_code = 2400;
static bool fail_timer, fail_adc, fail_stat;
static TUYA_GPIO_LEVEL_E pin = TUYA_GPIO_LEVEL_LOW;
static TAL_TIMER_CB tick;
static void *tick_arg;

void *tal_malloc(size_t n) { return malloc(n); }
SYS_TIME_T tal_system_get_millisecond(void) { return now; }
OPERATE_RET tal_mutex_lock(MUTEX_HANDLE lock) { (void)lock; assert(!locked); locked = 1; return OPRT_OK; }
OPERATE_RET tal_mutex_unlock(MUTEX_HANDLE lock) { (void)lock; assert(locked); locked = 0; return OPRT_OK; }
OPERATE_RET tal_sw_timer_init(void) { return fail_timer ? OPRT_COM_ERROR : OPRT_OK; }
OPERATE_RET tal_sw_timer_create(TAL_TIMER_CB cb, void *arg, TIMER_ID *id)
{
    tick = cb;
    tick_arg = *id = arg;
    return OPRT_OK;
}
OPERATE_RET tal_sw_timer_start(TIMER_ID id, TIME_MS ms, TIMER_TYPE type)
{
    assert(id == tick_arg && ms == 250 && type == TAL_TIMER_CYCLE);
    return OPRT_OK;
}
OPERATE_RET tal_sw_timer_delete(TIMER_ID id) { (void)id; return OPRT_OK; }
OPERATE_RET tal_log_print_secure(BOOL_T constant, TAL_LOG_LEVEL_E level, const char *file, int line, const char *fmt, ...)
{
    (void)constant; (void)level; (void)file; (void)line; (void)fmt;
    return OPRT_OK;
}
OPERATE_RET tkl_gpio_read(TUYA_GPIO_NUM_E gpio, TUYA_GPIO_LEVEL_E *out)
{
    (void)gpio;
    ++stat_reads;
    *out = pin;
    return fail_stat ? OPRT_COM_ERROR : OPRT_OK;
}
OPERATE_RET tkl_adc_read_data(TUYA_ADC_NUM_E port, int32_t *out, uint16_t len)
{
    (void)port;
    assert(locked && len == 1);
    ++adc_reads;
    *out = adc_code;
    return fail_adc ? OPRT_COM_ERROR : OPRT_OK;
}
uint32_t tkl_adc_ref_voltage_get(TUYA_ADC_NUM_E port) { (void)port; return 3300; }

int main(void)
{
    static DESK_BUDDY_POWER_CTX_T ctx = {.cfg = {.samples = 4, .divider_ratio = 2, .charge_active = TUYA_GPIO_LEVEL_LOW}};
    TDL_POWER_BATTERY_STATUS_T status;
    TDL_POWER_INTFS_T ops = {0};
    assert(tdl_power_battery_get_status(NULL, &status) == OPRT_INVALID_PARM);
    assert(!tdl_power_register("other", &ops, NULL, NULL));
    assert(tdl_power_battery_get_status(tdl_power_find("other"), &status) == OPRT_NOT_SUPPORTED);
    ops.battery_get_status = __power_battery_get_status;
    ops.battery_get_voltage = __power_battery_get_voltage;
    ops.charger_get_state = __power_charger_get_state;
    assert(!tdl_power_register("test", &ops, NULL, &ctx));
    ops = (TDL_POWER_INTFS_T){0};
    assert(!tdl_power_register("test", &ops, NULL, NULL));
    TDL_POWER_HANDLE h = tdl_power_find("test");
    assert(tdl_power_battery_get_status(h, NULL) == OPRT_INVALID_PARM);
    assert(!tdl_power_battery_get_status(h, &status));
    assert(status.sample_id == 1 && status.charger_valid && status.charger_active);
    assert(status.supply == TDL_POWER_SUPPLY_UNKNOWN && status.voltage_mv == 3868);
#if defined(ENABLE_POWER_ADC_DIAGNOSTICS) && ENABLE_POWER_ADC_DIAGNOSTICS
    assert(status.adc.raw_count == 4 && status.adc.input_mv == 1934);
    assert(status.adc.reference_mv == 3300 && status.adc.instant_mv == 3868);
    for (unsigned i = 0; i < 4; ++i) assert(status.adc.raw[i] == 2400);
#endif
    uint32_t mv;
    for (int i = 0; i < 20; ++i) {
        assert(!tdl_power_battery_get_voltage(h, &mv) && mv == status.voltage_mv);
        assert(!tdl_power_battery_get_status(h, &status) && status.sample_id == 1);
    }
    assert(adc_reads == 4 && stat_reads == 1);
    tick(tick_arg, tick_arg);
    tick(tick_arg, tick_arg);
    assert(!tdl_power_battery_get_status(h, &status));
    assert(status.sample_id == 3 && status.supply == TDL_POWER_SUPPLY_CHARGING);
#if defined(ENABLE_POWER_ADC_DIAGNOSTICS) && ENABLE_POWER_ADC_DIAGNOSTICS
    adc_code = 2300;
    tick(tick_arg, tick_arg);
    assert(!tdl_power_battery_get_status(h, &status));
    assert(status.adc.raw[3] == 2300 && status.adc.instant_mv == 3707);
    assert(status.voltage_mv == (3868U * 7 + 3707U + 4) / 8);
    adc_code = 2400;
#endif
    pin = TUYA_GPIO_LEVEL_HIGH;
    TDL_CHG_STATE_E raw;
    assert(!tdl_power_charger_get_state(h, &raw) && raw == TDL_CHG_DISCHARGE);
    fail_adc = fail_stat = true;
    tick(tick_arg, tick_arg);
    assert(!tdl_power_battery_get_status(h, &status));
    assert(!status.charger_valid && !status.voltage_mv);
#if defined(ENABLE_POWER_ADC_DIAGNOSTICS) && ENABLE_POWER_ADC_DIAGNOSTICS
    assert(status.adc.raw_count == 0 && !status.adc.instant_mv && !status.adc.raw[0]);
#endif
    assert(tdl_power_battery_get_voltage(h, &mv) == OPRT_COM_ERROR);
    fail_adc = fail_stat = false;
    fail_timer = true;
    DESK_BUDDY_POWER_CTX_T fallback = {.cfg = ctx.cfg};
    assert(!__power_battery_get_status(&fallback, &status) && status.sample_id == 1);
    now = 249;
    assert(!__power_battery_get_status(&fallback, &status) && status.sample_id == 1);
    now = 250;
    assert(!__power_battery_get_status(&fallback, &status) && status.sample_id == 2);
    assert(!locked);
    return 0;
}
