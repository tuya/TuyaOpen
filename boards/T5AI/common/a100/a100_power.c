/**
 * @file a100_power.c
 * @brief A100 battery monitor.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
/* A100: GPIO12/ADC14 measures VBAT through the 3M/1M divider. */
#include "tuya_cloud_types.h"
#if ENABLE_POWER
#include "board_com_api.h"
#include "tal_api.h"
#include "tkl_adc.h"
#include "tkl_gpio.h"
#include "tdl_power_driver.h"

static const TDL_POWER_OCV_PT_T curve[] = {
    {3519, 0},  {3659, 10}, {3689, 20}, {3725, 30}, {3745, 40},  {3772, 50},
    {3819, 60}, {3877, 70}, {3959, 80}, {4086, 90}, {4169, 100},
};

static bool adc_ready;

static OPERATE_RET battery_voltage(TDD_POWER_DEV_HANDLE_T ctx, uint32_t *mv)
{
    if (!adc_ready) {
        TUYA_ADC_BASE_CFG_T cfg = {0};
        cfg.ch_list.data        = 1u << BOARD_BATTERY_ADC_CHANNEL;
        cfg.ch_nums             = 1;
        cfg.width               = 12;
        cfg.mode                = TUYA_ADC_CONTINUOUS;
        cfg.type                = TUYA_ADC_INNER_SAMPLE_VOL;
        cfg.conv_cnt            = 8;
        if (tkl_adc_init(TUYA_ADC_NUM_0, &cfg) != OPRT_OK) {
            return OPRT_COM_ERROR;
        }
        adc_ready = true;
    }

    // T5 returns calibrated millivolts. Discard the extremes before scaling.
    // One ADC acquisition/configuration per batch instead of eight cross-core setups.
    int32_t samples[8] = {0};
    if (tkl_adc_read_voltage(TUYA_ADC_NUM_0, samples, 8) != OPRT_OK) {
        return OPRT_COM_ERROR;
    }
    int32_t sum = 0, low = 2000, high = 0;
    for (unsigned i = 0; i < 8; ++i) {
        int32_t sample = samples[i];
        if (sample < 500 || sample > 1200) {
            PR_WARN("A100 ADC14 invalid sample %d mV", sample);
            return OPRT_COM_ERROR;
        }
        sum += sample;
        if (sample < low)
            low = sample;
        if (sample > high)
            high = sample;
    }
    *mv = ((sum - low - high) * 4 + 3) / 6;
    return OPRT_OK;
}

static OPERATE_RET charger_state(TDD_POWER_DEV_HANDLE_T ctx, TDL_CHG_STATE_E *out)
{
    unsigned votes[3] = {0};
    for (unsigned i = 0; i < 5; ++i) {
        TUYA_GPIO_LEVEL_E charging, full;
        if (tkl_gpio_read(BOARD_BATTERY_CHARGE_PIN, &charging) != OPRT_OK ||
            tkl_gpio_read(BOARD_BATTERY_FULL_PIN, &full) != OPRT_OK) {
            return OPRT_COM_ERROR;
        }
        TDL_CHG_STATE_E state = charging == TUYA_GPIO_LEVEL_LOW ? TDL_CHG_CHARGING
                                : full == TUYA_GPIO_LEVEL_LOW   ? TDL_CHG_FULL
                                                                : TDL_CHG_DISCHARGE;
        if (++votes[state] >= 3) {
            *out = state;
            return OPRT_OK;
        }
        tal_system_sleep(5);
    }
    return OPRT_COM_ERROR;
}

OPERATE_RET a100_register_power(void)
{
    OPERATE_RET          rt     = OPRT_OK;
    TUYA_GPIO_BASE_CFG_T input  = {.direct = TUYA_GPIO_INPUT, .mode = TUYA_GPIO_PULLUP};
    TUYA_GPIO_BASE_CFG_T enable = {
        .direct = TUYA_GPIO_OUTPUT,
        .mode   = TUYA_GPIO_PULLUP,
        .level  = TUYA_GPIO_LEVEL_HIGH,
    };
    TUYA_CALL_ERR_RETURN(tkl_gpio_init(BOARD_BATTERY_CHARGE_PIN, &input));
    TUYA_CALL_ERR_RETURN(tkl_gpio_init(BOARD_BATTERY_FULL_PIN, &input));
    TUYA_CALL_ERR_RETURN(tkl_gpio_init(BOARD_BATTERY_ENABLE_PIN, &enable));
    TUYA_CALL_ERR_RETURN(tkl_gpio_write(BOARD_BATTERY_ENABLE_PIN, TUYA_GPIO_LEVEL_HIGH));
    const TDL_POWER_INTFS_T ops  = {.battery_get_voltage = battery_voltage, .charger_get_state = charger_state};
    const TDL_POWER_INFO_T  info = {.battery = {
                                        .curve      = curve,
                                        .curve_cnt  = sizeof(curve) / sizeof(curve[0]),
                                        .v_empty_mv = 3519,
                                        .v_full_mv  = 4169,
                                    }};
    return tdl_power_register(POWER_NAME, &ops, &info, NULL);
}
#endif
