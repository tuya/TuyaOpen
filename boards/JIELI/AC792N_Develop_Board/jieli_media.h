/**
 * @file jieli_media.h
 * @brief Fixed board wiring shared by the native device table and TKL.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */
#pragma once

#if defined(JIELI_NATIVE_LCD)
#define TCFG_LCD_MIPI_ST7701S_480x800 1
#endif

/* Physical DSI lane indices, not logical channel numbers. */
#define JIELI_DSI_CLK 2
#define JIELI_DSI_D0  4
#define JIELI_DSI_D1  3

#define JIELI_CSI_CLK   CSI2_X0_LANE
#define JIELI_CSI_D0    CSI2_X1_LANE
#define JIELI_DVP_PCLK  67
#define JIELI_DVP_VSYNC 68
#define JIELI_DVP_HSYNC 69
#define JIELI_DVP_GROUP 0
#define JIELI_DVP_DATA                                                                                                 \
    {                                                                                                                  \
        57, 58, 59, 60, 61, 62, 63, 64, 65, 66                                                                         \
    }

#if (defined(ENABLE_BOARD_CAMERA_CSI2) || defined(JIELI_NATIVE_CSI2)) && \
    (defined(ENABLE_BOARD_CAMERA_DVP0) || defined(JIELI_NATIVE_DVP0))
#error "Select only one AC792N camera connector"
#elif defined(ENABLE_BOARD_CAMERA_CSI2) || defined(JIELI_NATIVE_CSI2)
#if defined(JIELI_NATIVE_CSI2)
#define TCFG_VIDEO0_IIC_SEL "iic2"
#endif
#define JIELI_CAMERA_XCLK  74
#define JIELI_CAMERA_RESET 76
#define JIELI_CAMERA_PWDN  75
#define JIELI_CAMERA_BUS_PINS                                                                                          \
    {                                                                                                                  \
        JIELI_CAMERA_PWDN, JIELI_BOARD_IIC2_SCL_PIN, JIELI_BOARD_IIC2_SDA_PIN                                          \
    }
#elif defined(ENABLE_BOARD_CAMERA_DVP0) || defined(JIELI_NATIVE_DVP0)
#if defined(JIELI_NATIVE_DVP0)
#define TCFG_VIDEO0_IIC_SEL "iic1"
#endif
#define JIELI_CAMERA_XCLK  56
#define JIELI_CAMERA_RESET 73
#define JIELI_CAMERA_PWDN  (-1)
#define JIELI_CAMERA_BUS_PINS                                                                                          \
    {                                                                                                                  \
        JIELI_DVP_PCLK, JIELI_DVP_HSYNC, JIELI_DVP_VSYNC, JIELI_BOARD_IIC1_SCL_PIN, JIELI_BOARD_IIC1_SDA_PIN           \
    }
#endif

#if defined(JIELI_NATIVE_CSI2) || defined(JIELI_NATIVE_DVP0)
#define TCFG_VIDEO0_PORTS_GROUP 'A'
#define TCFG_VIDEO0_XCLK        JIELI_CAMERA_XCLK
#define TCFG_VIDEO0_RESET       JIELI_CAMERA_RESET
#define TCFG_VIDEO0_PWDN        JIELI_CAMERA_PWDN
#endif
