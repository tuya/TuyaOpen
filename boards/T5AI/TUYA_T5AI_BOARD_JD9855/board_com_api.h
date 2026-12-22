/**
 * @file board_com_api.h
 * @brief Board-level hardware registration API for TUYA_T5AI_BOARD_JD9855
 *
 * This board pairs a T5AI SoC with:
 *   - JD9855 QSPI 360x360 RGB565 LCD
 *   - CST816X I2C single-point touch controller
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 */

#ifndef __BOARD_COM_API_H__
#define __BOARD_COM_API_H__

#include "tuya_cloud_types.h"

/* ---- LCD / TP driver headers ---- */
#include "tdd_disp_jd9855.h"
#include "tdd_tp_cst816x.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A100 battery wiring: 3M/1M divider; CHRG/STDBY active low. */
#if ENABLE_POWER
OPERATE_RET a100_register_power(void);
#endif
#define BOARD_BATTERY_ADC_PIN TUYA_GPIO_NUM_12
#define BOARD_BATTERY_ADC_CHANNEL 14
#define BOARD_BATTERY_ENABLE_PIN TUYA_GPIO_NUM_14
#define BOARD_BATTERY_CHARGE_PIN TUYA_GPIO_NUM_53
#define BOARD_BATTERY_FULL_PIN TUYA_GPIO_NUM_54

/* ---- LCD (JD9855 QSPI) ----
 * TODO: replace placeholder GPIO pins with actual board wiring. */
#define BOARD_LCD_RST_PIN              TUYA_GPIO_NUM_50
#define BOARD_LCD_QSPI_PORT            TUYA_QSPI_NUM_0
#define BOARD_LCD_QSPI_CLK             (80 * 1000000)

#define BOARD_LCD_BL_TYPE              TUYA_DISP_BL_TP_PWM
#define BOARD_LCD_BL_PWM_ID            TUYA_PWM_NUM_3

#define BOARD_LCD_POWER_PIN            TUYA_GPIO_NUM_MAX

#define BOARD_LCD_WIDTH                360
#define BOARD_LCD_HEIGHT               360
#define BOARD_LCD_X_OFFSET             0
#define BOARD_LCD_Y_OFFSET             0
#define BOARD_LCD_PIXELS_FMT           TUYA_PIXEL_FMT_RGB565
#define BOARD_LCD_ROTATION             TUYA_DISPLAY_ROTATION_0

/* ---- Touch (CST816X I2C) ----
 * TODO: replace placeholder GPIO pins with actual board wiring.
 * INT pin may be TUYA_GPIO_NUM_MAX if unused. */
#define BOARD_TP_I2C_PORT              TUYA_I2C_NUM_0
#define BOARD_TP_I2C_SCL_PIN           TUYA_GPIO_NUM_20
#define BOARD_TP_I2C_SDA_PIN           TUYA_GPIO_NUM_21
#define BOARD_TP_RST_PIN               TUYA_GPIO_NUM_48
#define BOARD_TP_INT_PIN               TUYA_GPIO_NUM_49

/* ---- Audio (speaker enable) ----
 * TODO: replace placeholder GPIO pin with actual board wiring. */
#define BOARD_SPEAKER_EN_PIN           TUYA_GPIO_NUM_8

/* ---- Button ----
 * nick: GPIO 与 A100 完全一致（A100 代码 tuya_device_board.h）：
 *   GPIO46 = 电源键 POWER KEY（net_pin）
 *   GPIO47 = 打断键 AI KEY（audio_trigger_pin）
 * A100 passes low_detect=FALSE for both keys: pressed=HIGH, released=LOW. */
#define BOARD_BUTTON_PIN               TUYA_GPIO_NUM_46
#define BOARD_BUTTON2_PIN              TUYA_GPIO_NUM_47
#define BOARD_POWER_KEY_ACTIVE_LV      TUYA_GPIO_LEVEL_HIGH
#define BOARD_AI_KEY_ACTIVE_LV         TUYA_GPIO_LEVEL_HIGH
#define BOARD_BUTTON_ACTIVE_LV         BOARD_POWER_KEY_ACTIVE_LV

OPERATE_RET board_register_hardware(void);

#ifdef __cplusplus
}
#endif

#endif /* __BOARD_COM_API_H__ */
