/**
 * @file board_com_api.h
 * @brief AWS_T5AI_KI_BOARD (T5AI-Core + Ki-board expansion board v0.3) hardware APIs.
 * @version 0.1
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __BOARD_COM_API_H__
#define __BOARD_COM_API_H__

#include <stdbool.h>
#include <stdint.h>
#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/***********************************************************
************************macro define************************
***********************************************************/
/* T5AI-Core onboard audio PA & indicator LED & core button */
#define BOARD_SPEAKER_EN_PIN        TUYA_GPIO_NUM_39
#define BOARD_LED_PIN               TUYA_GPIO_NUM_9
#define BOARD_LED_ACTIVE_LV         TUYA_GPIO_LEVEL_HIGH
#define BOARD_CORE_BUTTON_PIN       TUYA_GPIO_NUM_29
#define BOARD_CORE_BUTTON_NAME      "core_btn"

/* 6 mechanical keys in physical layout order (K1..K6), active-low */
#define BOARD_KEY1_PIN              TUYA_GPIO_NUM_24
#define BOARD_KEY2_PIN              TUYA_GPIO_NUM_26
#define BOARD_KEY3_PIN              TUYA_GPIO_NUM_23
#define BOARD_KEY4_PIN              TUYA_GPIO_NUM_32
#define BOARD_KEY5_PIN              TUYA_GPIO_NUM_27
#define BOARD_KEY6_PIN              TUYA_GPIO_NUM_25
#define BOARD_KEY_ACTIVE_LV         TUYA_GPIO_LEVEL_LOW

/* EC11 rotary encoder: A/B external 10k pull-up + RC; SW internal pull-up active-low */
#define BOARD_ENC_A_PIN             TUYA_GPIO_NUM_20
#define BOARD_ENC_B_PIN             TUYA_GPIO_NUM_21
#define BOARD_ENC_SW_PIN            TUYA_GPIO_NUM_22
#define BOARD_ENC_BUTTON_NAME       "enc_btn"

/* ST7789P3 12P 320x240 landscape SPI0 LCD */
#define BOARD_LCD_SPI_PORT          TUYA_SPI_NUM_0
#define BOARD_LCD_SPI_CLK           48000000U
#define BOARD_LCD_SPI_SCK_PIN       TUYA_GPIO_NUM_14
#define BOARD_LCD_SPI_CS_PIN        TUYA_GPIO_NUM_15
#define BOARD_LCD_SPI_MOSI_PIN      TUYA_GPIO_NUM_16
#define BOARD_LCD_SPI_DC_PIN        TUYA_GPIO_NUM_17
#define BOARD_LCD_SPI_RST_PIN       TUYA_GPIO_NUM_6
#define BOARD_LCD_TE_PIN            TUYA_GPIO_NUM_7  /* Keep floating input (FPC TE via 10k) */
#define BOARD_LCD_BL_PIN            TUYA_GPIO_NUM_8
#define BOARD_LCD_BL_ACTIVE_LV      TUYA_GPIO_LEVEL_HIGH
#define BOARD_LCD_POWER_PIN         TUYA_GPIO_NUM_MAX
#define BOARD_LCD_WIDTH             320U
#define BOARD_LCD_HEIGHT            240U
#define BOARD_LCD_MADCTL            0xA0U

/* 7x WS2812 RGB LEDs (LED1..LED6 under K1..K6, LED7 at EC11) on SPI1 MOSI (P4) */
#define BOARD_WS2812_SPI_PORT       TUYA_SPI_NUM_1
#define BOARD_WS2812_DATA_PIN       TUYA_GPIO_NUM_4
#define BOARD_WS2812_PWR_PIN        TUYA_GPIO_NUM_18 /* Active-high VDD_LED switch */
#define BOARD_WS2812_COUNT          7U

/* Battery ADC divider (T5AI-Core V1.0.1: P28 = ADC ch 4) & charger status (P38 = CHG_DET_N) */
#define BOARD_BAT_ADC_PORT          TUYA_ADC_NUM_0
#define BOARD_BAT_ADC_CH            4U
#define BOARD_BAT_DIVIDER_RATIO     4.76f
#define BOARD_BAT_CHRG_PIN          TUYA_GPIO_NUM_38
#define BOARD_BAT_CHRG_ACTIVE_LV    TUYA_GPIO_LEVEL_LOW

/***********************************************************
***********************typedef define***********************
***********************************************************/
/**
 * @brief Callback invoked when the EC11 rotary encoder steps by one or more detents.
 * @param[in] delta     Signed detent steps (+1 = CW, -1 = CCW).
 * @param[in] count     Accumulated detent position after applying delta.
 * @param[in] user_data User context pointer registered with board_encoder_register_cb().
 */
typedef void (*BOARD_ENCODER_CB)(int32_t delta, int32_t count, void *user_data);

/***********************************************************
********************function declaration********************
***********************************************************/
/**
 * @brief Registers all hardware peripherals on the AWS_T5AI_KI_BOARD.
 *
 * Peripherals registered:
 *  - Onboard audio codec (mic + speaker PA on P39) & core LED (P9)
 *  - ST7789P3 320x240 SPI0 LCD (DISPLAY_NAME)
 *  - 6 mechanical keys (BUTTON_NAME..BUTTON_NAME_6), encoder push ("enc_btn"), core button ("core_btn")
 *  - 7x WS2812 RGB pixel LEDs on SPI1 + P18 VDD_LED enable (LEDS_PIXEL_NAME)
 *  - EC11 rotary encoder quadrature decoder (A=P20, B=P21, SW=P22)
 *  - Battery ADC fuel gauge (P28/ADC4) + charger detection (P38) via tdd_power_soc (POWER_NAME)
 *
 * @return OPRT_OK on success, or an error code on failure.
 */
OPERATE_RET board_register_hardware(void);

/**
 * @brief Enable or disable the 5V VDD_LED power rail (P18) for the 7x WS2812 chain.
 */
OPERATE_RET board_ws2812_power_set(bool enable);

/**
 * @brief Map logical key LED index (0..5 = K1..K6, 6 = EC11) to physical WS2812 chain index.
 *        On the v0.3 baseboard positions 3 and 4 (LED4/LED5) are swapped on the wire.
 */
uint8_t board_ws2812_logical_to_phys(uint8_t logical_idx);

/**
 * @brief Get accumulated EC11 rotary encoder detent count.
 */
int32_t board_encoder_get_count(void);

/**
 * @brief Atomically read and clear the EC11 detent delta since the last call.
 */
int32_t board_encoder_get_delta(void);

/**
 * @brief Check whether the EC11 push switch (P22) is currently pressed.
 */
bool board_encoder_is_pressed(void);

/**
 * @brief Register an optional callback invoked whenever the EC11 rotates by a detent.
 */
void board_encoder_register_cb(BOARD_ENCODER_CB cb, void *user_data);

#ifdef __cplusplus
}
#endif

#endif /* __BOARD_COM_API_H__ */
