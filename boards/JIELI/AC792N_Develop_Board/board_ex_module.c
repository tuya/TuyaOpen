/**
 * @file board_ex_module.c
 * @brief Board-level extension modules (display / camera) for AC792N_Develop_Board.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"
#include "board_ex_module.h"

#if defined(ENABLE_TP) && (ENABLE_TP == 1)
#if defined(JIELI_BOARD_TP_CST3240) && (JIELI_BOARD_TP_CST3240 == 1)
#include "tdd_tp_cst3240.h"
#elif defined(JIELI_BOARD_TP_GT911) && (JIELI_BOARD_TP_GT911 == 1)
#include "tdd_tp_gt911.h"
#elif defined(JIELI_BOARD_TP_CST816X) && (JIELI_BOARD_TP_CST816X == 1)
#include "tdd_tp_cst816x.h"
#else
#include "tdd_tp_ft6336.h"
#endif

#ifndef DISPLAY_NAME
#define DISPLAY_NAME "display"
#endif
#endif

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
static OPERATE_RET __board_register_display(void)
{
    TDD_DISP_MIPI_BOARD_IO_T io;

    memset(&io, 0, sizeof(io));
    io.reset.pin            = BOARD_LCD_RESET_PIN;
    io.reset.active_level   = BOARD_LCD_RESET_ACTIVE_LEVEL;
    io.power.pin            = BOARD_LCD_POWER_PIN;
    io.power.active_level   = TUYA_GPIO_LEVEL_LOW;
    io.bl.type              = TUYA_DISP_BL_TP_GPIO;
    io.bl.gpio.pin          = BOARD_LCD_BL_PIN;
    io.bl.gpio.active_level = BOARD_LCD_BL_ACTIVE_LEVEL;
    io.rotation             = TUYA_DISPLAY_ROTATION_0;
    io.is_swap              = false;
    io.input_decompress     = false;
    io.power_owned_by_tdd   = false;

    return tdd_disp_mipi_st7701s_register((char *)DISPLAY_NAME, &io);
}
#endif

#if defined(ENABLE_TP) && (ENABLE_TP == 1)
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

#if defined(JIELI_BOARD_TP_CST3240) && (JIELI_BOARD_TP_CST3240 == 1)
    TDD_TP_CST3240_INFO_T cst3240_cfg = {
        .rst_pin  = (TUYA_GPIO_NUM_E)JIELI_BOARD_TP_RST_PIN,
        .intr_pin = (TUYA_GPIO_NUM_E)JIELI_BOARD_TP_INT_PIN,
        .i2c_cfg  = i2c_cfg,
        .tp_cfg   = tp_cfg,
    };
    return tdd_tp_i2c_cst3240_register((char *)DISPLAY_NAME, &cst3240_cfg);
#elif defined(JIELI_BOARD_TP_GT911) && (JIELI_BOARD_TP_GT911 == 1)
    TDD_TP_GT911_INFO_T gt911_cfg = {
        .i2c_cfg = i2c_cfg,
        .tp_cfg  = tp_cfg,
    };
    return tdd_tp_i2c_gt911_register((char *)DISPLAY_NAME, &gt911_cfg);
#elif defined(JIELI_BOARD_TP_CST816X) && (JIELI_BOARD_TP_CST816X == 1)
    TDD_TP_CST816X_INFO_T cst816_cfg = {
        .rst_pin  = (TUYA_GPIO_NUM_E)JIELI_BOARD_TP_RST_PIN,
        .intr_pin = (TUYA_GPIO_NUM_E)JIELI_BOARD_TP_INT_PIN,
        .i2c_cfg  = i2c_cfg,
        .tp_cfg   = tp_cfg,
    };
    return tdd_tp_i2c_cst816x_register((char *)DISPLAY_NAME, &cst816_cfg);
#else
    TDD_TP_FT6336_INFO_T ft6236_cfg = {
        .rst_pin  = (TUYA_GPIO_NUM_E)JIELI_BOARD_TP_RST_PIN,
        .intr_pin = (TUYA_GPIO_NUM_E)JIELI_BOARD_TP_INT_PIN,
        .i2c_cfg  = i2c_cfg,
        .tp_cfg   = tp_cfg,
    };
    return tdd_tp_i2c_ft6336_register((char *)DISPLAY_NAME, &ft6236_cfg);
#endif
}
#endif /* ENABLE_TP */

#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)
static OPERATE_RET __board_register_camera(void)
{
    TDD_CAMERA_MIPI_CSI_CFG_T cam_cfg = {
        .board_cfg = TUYA_MIPI_CSI_BOARD_CFG_INIT_DEFAULT,
        .sensor_cfg =
            {
                .width  = BOARD_CAM_WIDTH,
                .height = BOARD_CAM_HEIGHT,
                .fps    = BOARD_CAM_FPS,
                .format = TUYA_FRAME_FMT_UNKNOWN,
            },
        .max_width            = BOARD_CAM_MAX_WIDTH,
        .max_height           = BOARD_CAM_MAX_HEIGHT,
        .max_fps              = BOARD_CAM_MAX_FPS,
        .supported_raw_fmts   = TDL_CAMERA_FMT_YUV422,
        .supported_enc_fmts   = TDL_CAMERA_FMT_JPEG,
        .allow_dual_stream    = true,
        .encoded_max_au_bytes = 128U * 1024U,
        .pull_fmt             = TUYA_FRAME_FMT_YUV420,
    };

    return tdd_camera_mipi_csi_register((char *)CAMERA_NAME, &cam_cfg);
}
#endif

#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && defined(JIELI_AC792N_CAMERA_DVP0) && (JIELI_AC792N_CAMERA_DVP0 == 1)
static OPERATE_RET __board_register_dvp_camera(void)
{
    TDD_DVP_SR_CFG_T dvp_cfg = {
        .usr_cfg =
            {
                .pwr = {.pin = TUYA_GPIO_NUM_MAX},
                .rst = {.pin = TUYA_GPIO_NUM_MAX},
                .i2c = {.port = TUYA_I2C_NUM_MAX, .clk = TUYA_GPIO_NUM_MAX, .sda = TUYA_GPIO_NUM_MAX},
                .clk = 24000000,
            },
        .max_fps    = 30,
        .max_width  = 1280,
        .max_height = 800,
        .fmt        = TUYA_FRAME_FMT_YUV422,
    };
    TDD_DVP_SR_INTFS_T dvp_intfs = {0};

    return tdl_camera_dvp_device_register((char *)CAMERA_NAME, &dvp_cfg, &dvp_intfs);
}
#endif

OPERATE_RET board_register_ex_module(void)
{
    OPERATE_RET ret = OPRT_OK;

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
    ret = __board_register_display();
    if (ret != OPRT_OK) {
        return ret;
    }
#endif

#if defined(ENABLE_TP) && (ENABLE_TP == 1)
    ret = __board_register_touch();
    if (ret != OPRT_OK) {
        return ret;
    }
#endif

#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)
    ret = __board_register_camera();
    if (ret != OPRT_OK) {
        return ret;
    }
#endif

#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && defined(JIELI_AC792N_CAMERA_DVP0) && (JIELI_AC792N_CAMERA_DVP0 == 1)
    ret = __board_register_dvp_camera();
    if (ret != OPRT_OK) {
        return ret;
    }
#endif

    return ret;
}
