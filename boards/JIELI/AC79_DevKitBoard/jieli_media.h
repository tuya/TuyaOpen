/**
 * @file jieli_media.h
 * @brief Fixed board wiring shared by the native device table and TKL.
 * @copyright Copyright (c) 2026 Tuya Inc.
 */
#pragma once

/* Flat GPIO numbers also work in board registration and pin arbitration. */
#define JIELI_CAMERA_XCLK               114
#define JIELI_CAMERA_RESET              115
#define JIELI_BOARD_CAMERA_HV_SYNC_SWAP 1
#define JIELI_DVP_PCLK                  8
#define JIELI_DVP_HSYNC                 9
#define JIELI_DVP_VSYNC                 10
#define JIELI_DVP_GROUP                 ISC_GROUPA
#define JIELI_DVP_DATA                                                                                                 \
    {                                                                                                                  \
        7, 6, 5, 4, 3, 2, 1, 0, -1, -1                                                                                 \
    }
#define JIELI_CAMERA_SPI_PORT 'C'

/* Exclude pins driven by the selected connector from general-purpose routes. */
#if defined(JIELI_BOARD_CAMERA_DVP)
#define JIELI_CAMERA_BUS_PINS                                                                                          \
    {                                                                                                                  \
        JIELI_DVP_PCLK, JIELI_DVP_HSYNC, JIELI_DVP_VSYNC, JIELI_BOARD_IIC0_SCL_PIN, JIELI_BOARD_IIC0_SDA_PIN           \
    }
#elif defined(JIELI_BOARD_CAMERA_SPI)
#define JIELI_CAMERA_BUS_PINS                                                                                          \
    {                                                                                                                  \
        2, 3, 4, JIELI_BOARD_IIC1_SCL_PIN, JIELI_BOARD_IIC1_SDA_PIN                                                    \
    }
#endif
