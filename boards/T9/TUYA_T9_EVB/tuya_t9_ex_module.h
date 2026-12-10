/**
 * @file tuya_t9_ex_module.h
 * @brief Board-level optional modules (display / camera) for the T9 EVB.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#ifndef __TUYA_T9_EX_MODULE_H__
#define __TUYA_T9_EX_MODULE_H__

#include "tuya_cloud_types.h"

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
#include "tdd_disp_mipi_jd9165t.h"
#endif

#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)
#include "tdd_camera_mipi_csi.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
#define BOARD_LCD_RESET_PIN          TUYA_GPIO_NUM_7
#define BOARD_LCD_RESET_ACTIVE_LEVEL TUYA_GPIO_LEVEL_LOW
#define BOARD_LCD_POWER_PIN          TUYA_GPIO_NUM_MAX
#define BOARD_LCD_BL_PIN             TUYA_GPIO_NUM_5
#define BOARD_LCD_BL_ACTIVE_LEVEL    TUYA_GPIO_LEVEL_HIGH
#endif

#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)
#ifndef CAMERA_NAME
#define CAMERA_NAME "camera"
#endif
#define BOARD_CAM_I2C_PORT      TUYA_I2C_NUM_0
#define BOARD_CAM_SCL_PIN       TUYA_GPIO_NUM_MAX
#define BOARD_CAM_SDA_PIN       TUYA_GPIO_NUM_MAX
#define BOARD_CAM_RESET_PIN     TUYA_GPIO_NUM_MAX
#define BOARD_CAM_RESET_LEVEL   TUYA_GPIO_LEVEL_HIGH
#define BOARD_CAM_POWER_PIN     TUYA_GPIO_NUM_MAX
#define BOARD_CAM_POWER_LEVEL   TUYA_GPIO_LEVEL_HIGH
#define BOARD_CAM_MCLK_PIN      TUYA_GPIO_NUM_MAX

#define BOARD_CAM_WIDTH         640U
#define BOARD_CAM_HEIGHT        480U
#define BOARD_CAM_FPS           30U
#define BOARD_CAM_RAW_MAX_BYTES (BOARD_CAM_WIDTH * BOARD_CAM_HEIGHT * 2U)
#define BOARD_CAM_ENC_AU_BYTES  (512U * 1024U)
#endif

/**
 * @brief Register the board's optional display / camera modules.
 * @return OPRT_OK on success, or the first module registration error.
 */
OPERATE_RET board_register_ex_module(void);

#ifdef __cplusplus
}
#endif

#endif /* __TUYA_T9_EX_MODULE_H__ */
