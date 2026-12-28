/**
 * @file board_com_api.c
 * @brief Register StackChan CoreS3 peripherals with TuyaOpen.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */

#include "board_com_api.h"
#include "tal_api.h"
#include <stdatomic.h>
#include "tdd_tp_esp_ft5x06.h"
#include "tdd_camera_esp_dvp.h"

#ifndef DISPLAY_NAME
#define DISPLAY_NAME "lcd"
#endif
#ifndef CAMERA_NAME
#define CAMERA_NAME "camera"
#endif
#ifndef AUDIO_CODEC_NAME
#define AUDIO_CODEC_NAME "audio"
#endif

static OPERATE_RET register_peripherals(void)
{
    OPERATE_RET rt = OPRT_OK;
    TUYA_CALL_ERR_RETURN(stackchan_base_init());
    TUYA_CALL_ERR_RETURN(stackchan_display_register(DISPLAY_NAME));
    TDD_TP_ESP_FT5X06_CFG_T touch = {
        .i2c_port   = 0,
        .i2c_sda_io = 12,
        .i2c_scl_io = 11,
        .rst_io     = -1,
        .int_io     = -1,
        .tp.tp_cfg  = {.x_max = 320, .y_max = 240},
    };
    TUYA_CALL_ERR_RETURN(tdd_tp_esp_i2c_ft5x06_register(DISPLAY_NAME, &touch));
    static const TDD_CAMERA_ESP_DVP_CFG_T cam = {
        .pin_pwdn      = -1,
        .pin_reset     = -1,
        .pin_xclk      = -1,
        .xclk_freq_hz  = 20000000,
        .pin_sccb_sda  = -1,
        .pin_sccb_scl  = -1,
        .sccb_i2c_port = 0,
        .pin_d0        = 39,
        .pin_d1        = 40,
        .pin_d2        = 41,
        .pin_d3        = 42,
        .pin_d4        = 15,
        .pin_d5        = 16,
        .pin_d6        = 48,
        .pin_d7        = 47,
        .pin_pclk      = 45,
        .pin_vsync     = 46,
        .pin_href      = 38,
    };
    TUYA_CALL_ERR_RETURN(tdd_camera_esp_dvp_register(CAMERA_NAME, &cam));
    TUYA_CALL_ERR_RETURN(stackchan_audio_register(AUDIO_CODEC_NAME));
    return stackchan_backlight(60);
}

OPERATE_RET board_register_hardware(void)
{
    static atomic_flag registering = ATOMIC_FLAG_INIT;
    static bool        ready;

    // Serialize registration before the shared I2C mutex exists.
    if (atomic_flag_test_and_set(&registering)) {
        return OPRT_RESOURCE_NOT_READY;
    }
    OPERATE_RET rc = ready ? OPRT_OK : register_peripherals();
    ready          = (rc == OPRT_OK);
    atomic_flag_clear(&registering);
    return rc;
}
