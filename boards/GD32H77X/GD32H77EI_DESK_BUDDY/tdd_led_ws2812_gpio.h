/**
 * @file tdd_led_ws2812_gpio.h
 * @brief GPIO bit-banged WS2812 LED driver.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#ifndef __TDD_LED_WS2812_GPIO_H__
#define __TDD_LED_WS2812_GPIO_H__

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TDD_LED_WS2812_GPIO_ORDER_RGB = 0,
    TDD_LED_WS2812_GPIO_ORDER_RBG,
    TDD_LED_WS2812_GPIO_ORDER_GRB,
    TDD_LED_WS2812_GPIO_ORDER_GBR,
    TDD_LED_WS2812_GPIO_ORDER_BRG,
    TDD_LED_WS2812_GPIO_ORDER_BGR,
} TDD_LED_WS2812_GPIO_ORDER_E;

typedef struct {
    TUYA_GPIO_NUM_E pin;
    uint32_t cpu_hz;
    uint8_t pixel_count;
    TDD_LED_WS2812_GPIO_ORDER_E order;
} TDD_LED_WS2812_GPIO_CHAIN_CFG_T;

typedef struct {
    uint8_t pixel_index;
    uint8_t red;
    uint8_t green;
    uint8_t blue;
} TDD_LED_WS2812_GPIO_PIXEL_CFG_T;

typedef struct TDD_LED_WS2812_GPIO_CHAIN_T TDD_LED_WS2812_GPIO_CHAIN_T;

TDD_LED_WS2812_GPIO_CHAIN_T *tdd_led_ws2812_gpio_chain_create(
    const TDD_LED_WS2812_GPIO_CHAIN_CFG_T *cfg);

OPERATE_RET tdd_led_ws2812_gpio_register(TDD_LED_WS2812_GPIO_CHAIN_T *chain,
                                         char *dev_name,
                                         const TDD_LED_WS2812_GPIO_PIXEL_CFG_T *cfg);

#ifdef __cplusplus
}
#endif

#endif /* __TDD_LED_WS2812_GPIO_H__ */
