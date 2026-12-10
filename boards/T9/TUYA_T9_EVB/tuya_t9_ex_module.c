/**
 * @file tuya_t9_ex_module.c
 * @brief Board-level optional modules (display / camera) for the T9 EVB.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#include "tal_api.h"
#include "tuya_t9_ex_module.h"

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
static OPERATE_RET __board_register_display(void)
{
    TDD_DISP_MIPI_BOARD_IO_T io;

    memset(&io, 0, sizeof(io));
    io.reset.pin          = BOARD_LCD_RESET_PIN;
    io.reset.active_level = BOARD_LCD_RESET_ACTIVE_LEVEL;
    io.power.pin          = BOARD_LCD_POWER_PIN;
    io.power.active_level = TUYA_GPIO_LEVEL_HIGH;

    io.bl.type              = TUYA_DISP_BL_TP_GPIO;
    io.bl.gpio.pin          = BOARD_LCD_BL_PIN;
    io.bl.gpio.active_level = BOARD_LCD_BL_ACTIVE_LEVEL;

    io.rotation           = TUYA_DISPLAY_ROTATION_270;
    io.is_swap            = false;
    io.input_decompress   = false;
    io.power_owned_by_tdd = false;
    io.max_inflight       = 4;

    return tdd_disp_mipi_jd9165t_register(DISPLAY_NAME, &io);
}
#endif

#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)
static OPERATE_RET __board_register_camera(void)
{
    TDD_CAMERA_MIPI_CSI_CFG_T cfg;

    memset(&cfg, 0, sizeof(cfg));

    cfg.board_cfg.port                    = BOARD_CAM_I2C_PORT;
    cfg.board_cfg.scl                     = BOARD_CAM_SCL_PIN;
    cfg.board_cfg.sda                     = BOARD_CAM_SDA_PIN;
    cfg.board_cfg.reset.pin               = BOARD_CAM_RESET_PIN;
    cfg.board_cfg.reset.active_level      = BOARD_CAM_RESET_LEVEL;
    cfg.board_cfg.power_ctrl.pin          = BOARD_CAM_POWER_PIN;
    cfg.board_cfg.power_ctrl.active_level = BOARD_CAM_POWER_LEVEL;
    cfg.board_cfg.clk                     = BOARD_CAM_MCLK_PIN;

    cfg.sensor_cfg.width  = BOARD_CAM_WIDTH;
    cfg.sensor_cfg.height = BOARD_CAM_HEIGHT;
    cfg.sensor_cfg.fps    = BOARD_CAM_FPS;
    cfg.sensor_cfg.format = TUYA_FRAME_FMT_UNKNOWN;

    cfg.max_width            = BOARD_CAM_WIDTH;
    cfg.max_height           = BOARD_CAM_HEIGHT;
    cfg.max_fps              = BOARD_CAM_FPS;
    cfg.supported_raw_fmts   = TDL_CAMERA_FMT_YUV422;
    cfg.supported_enc_fmts   = TDL_CAMERA_FMT_H264;
    cfg.allow_dual_stream    = true;
    cfg.raw_max_frame_bytes  = BOARD_CAM_RAW_MAX_BYTES;
    cfg.encoded_max_au_bytes = BOARD_CAM_ENC_AU_BYTES;

    cfg.pull_fmt   = TUYA_FRAME_FMT_NV12;
    cfg.h264_gop   = 30;
    cfg.h264_level = TUYA_ENCODE_BITRATE_LEVEL_MEDIUM;
    cfg.mirror     = false;
    cfg.flip       = false;

    return tdd_camera_mipi_csi_register((char *)CAMERA_NAME, &cfg);
}
#endif

OPERATE_RET board_register_ex_module(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
    TUYA_CALL_ERR_RETURN(__board_register_display());
#endif
#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)
    TUYA_CALL_ERR_RETURN(__board_register_camera());
#endif

    return rt;
}
