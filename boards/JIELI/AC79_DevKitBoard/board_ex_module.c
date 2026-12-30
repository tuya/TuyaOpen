/**
 * @file board_ex_module.c
 * @brief Board-level extension modules (display / touch / camera) for AC79_DevKitBoard.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"
#include "board_ex_module.h"

#if defined(ENABLE_MCU8080) && (ENABLE_MCU8080 == 1) && defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1)
#include "tdd_disp_ili9488.h"

#define JIELI_8080_DISPLAY_NAME   "display"
#define JIELI_8080_DISPLAY_WIDTH  320
#define JIELI_8080_DISPLAY_HEIGHT 480
#endif

#if defined(ENABLE_TP) && (ENABLE_TP == 1)
#include "tdd_tp_ft6336.h"
#include "tdd_tp_gt911.h"

#ifndef DISPLAY_NAME
#define DISPLAY_NAME "display"
#endif

#if defined(JIELI_BOARD_TP_RST_SHARED_WITH_LCD) && (JIELI_BOARD_TP_RST_SHARED_WITH_LCD == 1)
#define JIELI_TP_RST_PIN TUYA_GPIO_NUM_MAX
#else
#define JIELI_TP_RST_PIN ((TUYA_GPIO_NUM_E)JIELI_BOARD_TP_RST_PIN)
#endif

#if defined(JIELI_BOARD_TP_SWAP_XY) && (JIELI_BOARD_TP_SWAP_XY == 1)
#define JIELI_TP_SWAP_XY 1
#else
#define JIELI_TP_SWAP_XY 0
#endif
#if defined(JIELI_BOARD_TP_MIRROR_X) && (JIELI_BOARD_TP_MIRROR_X == 1)
#define JIELI_TP_MIRROR_X 1
#else
#define JIELI_TP_MIRROR_X 0
#endif
#if defined(JIELI_BOARD_TP_MIRROR_Y) && (JIELI_BOARD_TP_MIRROR_Y == 1)
#define JIELI_TP_MIRROR_Y 1
#else
#define JIELI_TP_MIRROR_Y 0
#endif
#endif

#ifndef CAMERA_NAME
#define CAMERA_NAME "camera"
#endif

#if defined(JIELI_BOARD_CAMERA_GC2145) && (JIELI_BOARD_CAMERA_GC2145 == 1)
#include "tdd_camera_dvp.h"
#include "tdd_camera_gc2145.h"

#define JIELI_CAMERA_DEV_NAME CAMERA_NAME
#define JIELI_CAMERA_ASC      "GC2145 on J1 (DVP)"
#elif defined(JIELI_BOARD_CAMERA_GC0310) && (JIELI_BOARD_CAMERA_GC0310 == 1)
#include "tdd_camera_dvp.h"
#include "tdd_camera_gc0310_spi.h"

#define JIELI_CAMERA_DEV_NAME CAMERA_NAME
#define JIELI_CAMERA_ASC      "GC0310 on J4 (SPI)"
#endif

#if defined(JIELI_8080_DISPLAY_NAME)
static OPERATE_RET __board_register_display(void)
{
    DISP_MCU8080_DEVICE_CFG_T disp_cfg = {
        .width     = JIELI_8080_DISPLAY_WIDTH,
        .height    = JIELI_8080_DISPLAY_HEIGHT,
        .x_offset  = 0,
        .y_offset  = 0,
        .pixel_fmt = TUYA_PIXEL_FMT_RGB565,
        .rotation  = TUYA_DISPLAY_ROTATION_0,
        .te_pin    = (TUYA_GPIO_NUM_E)JIELI_BOARD_LCD_TE_PIN,
        .te_mode   = TUYA_GPIO_IRQ_RISE,
        .clk       = 0,
        .data_bits = 8,
        .bl        = {.type = TUYA_DISP_BL_TP_NONE},
        .power     = {.pin = TUYA_GPIO_NUM_MAX, .active_level = TUYA_GPIO_LEVEL_LOW},
    };

    return tdd_disp_mcu8080_ili9488_register((char *)JIELI_8080_DISPLAY_NAME, &disp_cfg);
}
#endif

#if defined(ENABLE_TP) && (ENABLE_TP == 1)
static OPERATE_RET __board_register_touch(void)
{
    TDD_TP_I2C_CFG_T i2c_cfg = {
        .port    = TUYA_I2C_NUM_0,
        .scl_pin = (TUYA_PIN_NAME_E)JIELI_BOARD_IIC0_SCL_PIN,
        .sda_pin = (TUYA_PIN_NAME_E)JIELI_BOARD_IIC0_SDA_PIN,
    };
    TDD_TP_CONFIG_T tp_cfg = {
        .x_max = JIELI_BOARD_TP_X_MAX,
        .y_max = JIELI_BOARD_TP_Y_MAX,
        .flags =
            {
                .swap_xy  = JIELI_TP_SWAP_XY,
                .mirror_x = JIELI_TP_MIRROR_X,
                .mirror_y = JIELI_TP_MIRROR_Y,
            },
    };

#if defined(JIELI_BOARD_TP_GT911) && (JIELI_BOARD_TP_GT911 == 1)
    TDD_TP_GT911_INFO_T gt911_cfg = {
        .i2c_cfg = i2c_cfg,
        .tp_cfg  = tp_cfg,
    };
    return tdd_tp_i2c_gt911_register((char *)DISPLAY_NAME, &gt911_cfg);
#else
    TDD_TP_FT6336_INFO_T ft6236_cfg = {
        .rst_pin  = JIELI_TP_RST_PIN,
        .intr_pin = TUYA_GPIO_NUM_MAX,
        .i2c_cfg  = i2c_cfg,
        .tp_cfg   = tp_cfg,
    };
    return tdd_tp_i2c_ft6336_register((char *)DISPLAY_NAME, &ft6236_cfg);
#endif
}
#endif

#if defined(JIELI_CAMERA_DEV_NAME)
static OPERATE_RET __board_register_camera(void)
{
    OPERATE_RET           ret;
    TDD_DVP_SR_USR_CFG_T  camera_cfg = {
         .pwr = {.pin = TUYA_GPIO_NUM_MAX, .active_level = TUYA_GPIO_LEVEL_LOW},
         .rst = {.pin = (TUYA_GPIO_NUM_E)JIELI_CAMERA_RESET, .active_level = TUYA_GPIO_LEVEL_LOW},
         .i2c = {.port = BOARD_CAMERA_I2C_PORT, .clk = BOARD_CAMERA_I2C_SCL, .sda = BOARD_CAMERA_I2C_SDA},
         .clk = 24000000U,
    };

#if defined(JIELI_BOARD_CAMERA_GC2145) && (JIELI_BOARD_CAMERA_GC2145 == 1)
    ret = tdd_camera_dvp_gc2145_register((char *)JIELI_CAMERA_DEV_NAME, &camera_cfg);
#else
    ret = tdd_camera_gc0310_spi_register((char *)JIELI_CAMERA_DEV_NAME, &camera_cfg);
#endif
    if (ret != OPRT_OK) {
        return ret;
    }
    PR_NOTICE("camera module: %s", JIELI_CAMERA_ASC);
    return OPRT_OK;
}
#endif

OPERATE_RET board_register_ex_module(void)
{
    OPERATE_RET ret = OPRT_OK;

#if defined(JIELI_8080_DISPLAY_NAME)
    ret = __board_register_display();
    if (ret != OPRT_OK) {
        return ret;
    }
#endif

#if defined(ENABLE_TP) && (ENABLE_TP == 1)
    {
        OPERATE_RET tp_rt = __board_register_touch();
        if (tp_rt != OPRT_OK) {
            PR_ERR("touch panel register failed: %d", tp_rt);
        }
    }
#endif

#if defined(JIELI_CAMERA_DEV_NAME)
    ret = __board_register_camera();
    if (ret != OPRT_OK) {
        return ret;
    }
#endif

    return ret;
}
