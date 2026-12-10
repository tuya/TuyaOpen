/**
 * @file tuya_t9_ex_module.h
 * @brief Board-level extension modules (display) for the T9 EVB.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#ifndef __TUYA_T9_EX_MODULE_H__
#define __TUYA_T9_EX_MODULE_H__

#include "tuya_cloud_types.h"

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
#include "tdd_disp_mipi_jd9165t.h"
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

/**
 * @brief Register the board's optional display module.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET board_register_ex_module(void);

#ifdef __cplusplus
}
#endif

#endif /* __TUYA_T9_EX_MODULE_H__ */
