/**
 * @file board_ex_module.h
 * @brief Board-level extension modules (display) for AC792N_Develop_Board.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __AC792N_BOARD_EX_MODULE_H__
#define __AC792N_BOARD_EX_MODULE_H__

#include "tuya_cloud_types.h"

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
#include "tdd_disp_mipi_st7701s.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
#ifndef DISPLAY_NAME
#define DISPLAY_NAME "display"
#endif
#define BOARD_LCD_RESET_PIN          TUYA_GPIO_NUM_16
#define BOARD_LCD_RESET_ACTIVE_LEVEL TUYA_GPIO_LEVEL_LOW
#define BOARD_LCD_POWER_PIN          TUYA_GPIO_NUM_MAX
#define BOARD_LCD_BL_PIN             TUYA_GPIO_NUM_17
#define BOARD_LCD_BL_ACTIVE_LEVEL    TUYA_GPIO_LEVEL_HIGH
#endif

/**
 * @brief Register optional display module for AC792N_Develop_Board.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET board_register_ex_module(void);

#ifdef __cplusplus
}
#endif

#endif /* __AC792N_BOARD_EX_MODULE_H__ */
