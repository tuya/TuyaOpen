#ifndef TDD_POWER_DESKBUDDY_H
#define TDD_POWER_DESKBUDDY_H

#include "tuya_cloud_types.h"
#include "tdl_power_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* PF6 senses switched VDD. Above the cell range, USB can drive it via D4. */
#define DESK_BUDDY_EXTERNAL_MV 4300U

typedef struct {
    TUYA_ADC_NUM_E adc_num;
    uint8_t adc_ch;
    uint16_t ref_mv;
    uint8_t samples;
    float divider_ratio;
    TUYA_GPIO_NUM_E charge_pin;
    TUYA_GPIO_LEVEL_E charge_active;
    /* Optional main power latch. Set pin >= TUYA_GPIO_NUM_MAX to disable. */
    TUYA_GPIO_NUM_E power_hold_pin;
    TUYA_GPIO_LEVEL_E power_hold_on_level;
    TUYA_GPIO_LEVEL_E power_hold_off_level;
    TDL_POWER_INFO_T info;
} TDD_POWER_DESKBUDDY_CFG_T;

OPERATE_RET tdd_power_deskbuddy_register(const char *name,
                                         const TDD_POWER_DESKBUDDY_CFG_T *cfg);

#ifdef __cplusplus
}
#endif

#endif /* TDD_POWER_DESKBUDDY_H */
