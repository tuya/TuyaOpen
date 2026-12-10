/**
 * @file board_ex_module.h
 * @brief Board-level extension modules (display / touch / camera) for AC79_DevKitBoard.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __AC79_BOARD_EX_MODULE_H__
#define __AC79_BOARD_EX_MODULE_H__

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#if defined(JIELI_BOARD_CAMERA_GC2145) && (JIELI_BOARD_CAMERA_GC2145 == 1)
#define BOARD_CAMERA_I2C_PORT  TUYA_I2C_NUM_0
#define BOARD_CAMERA_I2C_SCL   JIELI_BOARD_IIC0_SCL_PIN
#define BOARD_CAMERA_I2C_SDA   JIELI_BOARD_IIC0_SDA_PIN
#define BOARD_CAMERA_RST_PIN   TUYA_GPIO_NUM_115 /* PH3 */
#define BOARD_CAMERA_POWER_PIN TUYA_GPIO_NUM_MAX
#define BOARD_CAMERA_CLK       24000000
#elif defined(JIELI_BOARD_CAMERA_GC0310) && (JIELI_BOARD_CAMERA_GC0310 == 1)
#define BOARD_CAMERA_I2C_PORT  TUYA_I2C_NUM_1
#define BOARD_CAMERA_I2C_SCL   JIELI_BOARD_IIC1_SCL_PIN
#define BOARD_CAMERA_I2C_SDA   JIELI_BOARD_IIC1_SDA_PIN
#define BOARD_CAMERA_RST_PIN   TUYA_GPIO_NUM_115 /* PH3 */
#define BOARD_CAMERA_POWER_PIN TUYA_GPIO_NUM_MAX
#define BOARD_CAMERA_CLK       24000000
#endif

/**
 * @brief Register optional display, touch, and camera modules for AC79_DevKitBoard.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET board_register_ex_module(void);

#ifdef __cplusplus
}
#endif

#endif /* __AC79_BOARD_EX_MODULE_H__ */
