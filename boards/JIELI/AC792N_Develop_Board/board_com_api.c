/**
 * @file board_com_api.c
 * @author Tuya Inc.
 * @brief Board-level hardware registration for the AC792N dev board.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "board_com_api.h"

#if defined(ENABLE_JIELI_ADKEY_BUTTON) && (ENABLE_JIELI_ADKEY_BUTTON == 1)
#include "tdd_button_adc.h"
#endif

#if defined(ENABLE_MEDIA) && (ENABLE_MEDIA == 1)
#include "tdd_audio.h"
#include "tkl_audio.h"

#ifndef AUDIO_CODEC_NAME
#define AUDIO_CODEC_NAME "audio_codec"
#endif
#endif

#if defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
#include "tdd_disp_mipi_st7701s.h"

#ifndef DISPLAY_NAME
#define DISPLAY_NAME "display"
#endif

/* AC792N_Develop_Board ST7701S wiring:
 * - Reset: IO_PORTB_00 (GPIO 16), active low
 * - Backlight: IO_PORTB_01 (GPIO 17), active high */
#define JIELI_DISPLAY_RESET_PIN TUYA_GPIO_NUM_16
#define JIELI_DISPLAY_BL_PIN    TUYA_GPIO_NUM_17
#endif

#if defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)
#include "tdd_camera_mipi_csi.h"

#ifndef CAMERA_NAME
#define CAMERA_NAME "camera"
#endif
#endif

#if 0
/* AC792N_Develop_Board defaults to CAM1 MIPI-CSI2. Set to 1 (with
 * CONFIG_ENABLE_DVP=y and CONFIG_ENABLE_BOARD_CAMERA_DVP0=y) to register the
 * CAM2 DVP0 camera instead. */
#if defined(ENABLE_DVP) && (ENABLE_DVP == 1)
#include "tdd_camera_dvp.h"

#ifndef CAMERA_NAME
#define CAMERA_NAME "camera"
#endif
#endif
#endif

/***********************************************************
************************macro define************************
***********************************************************/
/* AC792N_Develop_Board (AC7926A reference) K1 ADC ladder calibration. */
#define JIELI_K1_ADC_NUM     TUYA_ADC_NUM_0
#define JIELI_K1_ADC_CHANNEL 0U /* PD00 / ADC_IO_CH_PD00 */
/* SDK ADKEY V0 is midpoint(0, V1=192), so slot 0 covers raw values 0..96. */
#define JIELI_K1_PRESSED_MIN 0U
#define JIELI_K1_PRESSED_MAX 96U

OPERATE_RET board_register_hardware(void)
{
    OPERATE_RET ret = OPRT_OK;

#if defined(ENABLE_MEDIA) && (ENABLE_MEDIA == 1)
    TDD_AUDIO_T5AI_T audio_cfg = {
        .aec_enable       = FALSE,
        .ai_chn           = TKL_AI_0,
        .sample_rate      = TKL_AUDIO_SAMPLE_16K,
        .data_bits        = TKL_AUDIO_DATABITS_16,
        .channel          = TKL_AUDIO_CHANNEL_MONO,
        .spk_sample_rate  = TKL_AUDIO_SAMPLE_16K,
        .spk_pin          = 0,
        .spk_pin_polarity = 0,
    };
    ret = tdd_audio_register((char *)AUDIO_CODEC_NAME, audio_cfg);
    if (ret != OPRT_OK) {
        return ret;
    }
#endif

#if defined(ENABLE_JIELI_ADKEY_BUTTON) && (ENABLE_JIELI_ADKEY_BUTTON == 1)
    BUTTON_ADC_CFG_T button_cfg = {
        .adc_num     = JIELI_K1_ADC_NUM,
        .adc_ch      = JIELI_K1_ADC_CHANNEL,
        .pressed_min = JIELI_K1_PRESSED_MIN,
        .pressed_max = JIELI_K1_PRESSED_MAX,
    };
    ret = tdd_adc_button_register((char *)BUTTON_NAME, &button_cfg);
    if (ret != OPRT_OK) {
        return ret;
    }
#endif

#if defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
    {
        TDD_DISP_MIPI_BOARD_IO_T io;
        memset(&io, 0, sizeof(io));

        io.reset.pin            = JIELI_DISPLAY_RESET_PIN;
        io.reset.active_level   = TUYA_GPIO_LEVEL_LOW;
        io.power.pin            = TUYA_GPIO_NUM_MAX;
        io.power.active_level   = TUYA_GPIO_LEVEL_LOW;
        io.bl.type              = TUYA_DISP_BL_TP_GPIO;
        io.bl.gpio.pin          = JIELI_DISPLAY_BL_PIN;
        io.bl.gpio.active_level = TUYA_GPIO_LEVEL_HIGH;
        io.rotation             = TUYA_DISPLAY_ROTATION_0;
        io.is_swap              = false;
        io.input_decompress     = false;

        ret = tdd_disp_mipi_st7701s_register((char *)DISPLAY_NAME, &io);
        if (ret != OPRT_OK) {
            return ret;
        }
    }
#endif

#if defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)
    {
        TDD_CAMERA_MIPI_CSI_CFG_T cam_cfg = {
            .sensor_cfg =
                {
                    .width  = 1280,
                    .height = 720,
                    .fps    = 20,
                    .format = TUYA_FRAME_FMT_YUV420,
                },
            .max_width  = 1280,
            .max_height = 720,
            .max_fps    = 30,
            .pull_fmt   = TUYA_FRAME_FMT_YUV420,
        };
        ret = tdd_camera_mipi_csi_register((char *)CAMERA_NAME, &cam_cfg);
        if (ret != OPRT_OK) {
            return ret;
        }
    }
#endif

#if 0
#if defined(ENABLE_DVP) && (ENABLE_DVP == 1)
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

        ret = tdl_camera_dvp_device_register((char *)CAMERA_NAME, &dvp_cfg, &dvp_intfs);
        if (ret != OPRT_OK) {
            return ret;
        }
    }
#endif
#endif

    return ret;
}
