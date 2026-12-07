#ifndef TDD_POWER_DESKBUDDY_H
#define TDD_POWER_DESKBUDDY_H

#include "tuya_cloud_types.h"
#include "tdl_power_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    TUYA_ADC_NUM_E adc_num;
    uint8_t adc_ch;
    uint16_t ref_mv;
    uint8_t samples;
    float divider_ratio;
    TUYA_GPIO_NUM_E charge_pin;
    TUYA_GPIO_LEVEL_E charge_active;
    TDL_POWER_INFO_T info;
} TDD_POWER_DESKBUDDY_CFG_T;

OPERATE_RET tdd_power_deskbuddy_register(const char *name,
                                         const TDD_POWER_DESKBUDDY_CFG_T *cfg);

#ifdef __cplusplus
}
#endif

#endif /* TDD_POWER_DESKBUDDY_H */
