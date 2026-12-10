/**
 * @file tdd_tp_cst3240.h
 * @brief CST3240 capacitive touch controller driver header
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 *
 */

#ifndef __TDD_TP_CST3240_H__
#define __TDD_TP_CST3240_H__

#include "tuya_cloud_types.h"
#include "tdl_tp_driver.h"
#include "tdd_tp_i2c.h"

#ifdef __cplusplus
extern "C" {
#endif

/***********************************************************
************************macro define************************
***********************************************************/
#define CST3240_I2C_ADDR 0x5A

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef struct {
    TUYA_GPIO_NUM_E  rst_pin;
    TUYA_GPIO_NUM_E  intr_pin;
    TDD_TP_I2C_CFG_T i2c_cfg;
    TDD_TP_CONFIG_T  tp_cfg;
} TDD_TP_CST3240_INFO_T;

/***********************************************************
********************function declaration********************
***********************************************************/
/**
 * @brief Register a CST3240 I2C capacitive touch controller device
 *
 * @param name Device name (must match the display name used by LVGL)
 * @param cfg Pointer to CST3240 board configuration
 * @return OPRT_OK on success, error code otherwise
 */
OPERATE_RET tdd_tp_i2c_cst3240_register(char *name, TDD_TP_CST3240_INFO_T *cfg);

#ifdef __cplusplus
}
#endif

#endif /* __TDD_TP_CST3240_H__ */
