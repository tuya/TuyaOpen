#include "internal.h"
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

OPERATE_RET sc_media_init(void)
{
    CHECK(sc_display_register(DISPLAY_NAME));
    TDD_TP_ESP_FT5X06_CFG_T touch = {
        .i2c_port = 0, .i2c_sda_io = 12, .i2c_scl_io = 11,
        .rst_io = -1, .int_io = -1,
        .tp.tp_cfg = {.x_max = 320, .y_max = 240},
    };
    CHECK(tdd_tp_esp_i2c_ft5x06_register(DISPLAY_NAME, &touch));
    static const TDD_CAMERA_ESP_DVP_CFG_T cam = {
        .pin_pwdn = -1, .pin_reset = -1, .pin_xclk = -1, .xclk_freq_hz = 20000000,
        .pin_sccb_sda = -1, .pin_sccb_scl = -1, .sccb_i2c_port = 0,
        .pin_d0 = 39, .pin_d1 = 40, .pin_d2 = 41, .pin_d3 = 42,
        .pin_d4 = 15, .pin_d5 = 16, .pin_d6 = 48, .pin_d7 = 47,
        .pin_pclk = 45, .pin_vsync = 46, .pin_href = 38,
    };
    CHECK(tdd_camera_esp_dvp_register(CAMERA_NAME, &cam));
    CHECK(sc_audio_register(AUDIO_CODEC_NAME));
    return stackchan_backlight(60);
}
