/**
 * @file board_com_api.c
 * @author Tuya Inc.
 * @brief Board-level hardware registration for TUWEI_T5AI_A100.
 *
 * Registers:
 *   - Audio codec (T5AI internal, with AEC when ENABLE_AUDIO_AEC=1)
 *   - GPIO button (BUTTON_NAME from Kconfig)
 *   - JD9855 QSPI 360x360 RGB565 LCD
 *   - CST816X I2C single-point touch controller
 *
 * LED is intentionally NOT registered on this board.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tuya_cloud_types.h"
#include "tkl_gpio.h"
#include "tkl_pinmux.h"
#include "sc7a20h.h"
#include "tal_api.h"

#include "tdd_audio.h"
#include "tdd_button_gpio.h"

#include "board_com_api.h"

/***********************************************************
************************macro define************************
***********************************************************/

/***********************************************************
***********************typedef define***********************
***********************************************************/

/***********************************************************
********************function declaration********************
***********************************************************/

/***********************************************************
***********************variable define**********************
***********************************************************/

/***********************************************************
***********************function define**********************
***********************************************************/
// Probe lazily so a missing accelerometer cannot block board startup.
static const TDD_SC7A20_CFG_T imu_cfg = {
    .i2c_port = TUYA_I2C_NUM_1,
    .i2c_addr = SC7A20_I2C_ADDR_SA0_HIGH,
    .range    = SC7A20_RANGE_2G,
    .odr      = SC7A20_ODR_50HZ,
};

bool a100_motion_init(void)
{
    tkl_io_pinmux_config(BOARD_IMU_SCL_PIN, TUYA_IIC1_SCL);
    tkl_io_pinmux_config(BOARD_IMU_SDA_PIN, TUYA_IIC1_SDA);
    return tdd_sc7a20h_init(&imu_cfg) == OPRT_OK;
}

bool a100_motion_read(int16_t axes[3])
{
    SC7A20_ACCEL_DATA_T raw;
    if (!axes || tdd_sc7a20_read_accel(&imu_cfg, &raw) != OPRT_OK) {
        return false;
    }
    // Preserve the signed 10-bit counts expected by the gesture detector.
    axes[0] = raw.x >> 6;
    axes[1] = raw.y >> 6;
    axes[2] = raw.z >> 6;
    return true;
}

static OPERATE_RET __board_register_audio(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(AUDIO_CODEC_NAME)
    TDD_AUDIO_T5AI_T cfg = {0};
    memset(&cfg, 0, sizeof(TDD_AUDIO_T5AI_T));

#if defined(ENABLE_AUDIO_AEC) && (ENABLE_AUDIO_AEC == 1)
    cfg.aec_enable = 1;
#else
    cfg.aec_enable = 0;
#endif

    cfg.ai_chn      = TKL_AI_0;
    cfg.sample_rate = TKL_AUDIO_SAMPLE_16K;
    cfg.data_bits   = TKL_AUDIO_DATABITS_16;
    cfg.channel     = TKL_AUDIO_CHANNEL_MONO;

    cfg.spk_sample_rate  = TKL_AUDIO_SAMPLE_16K;
    cfg.spk_pin          = BOARD_SPEAKER_EN_PIN;
    cfg.spk_pin_polarity = TUYA_GPIO_LEVEL_LOW;

    TUYA_CALL_ERR_RETURN(tdd_audio_register(AUDIO_CODEC_NAME, cfg));
#endif
    return rt;
}

static OPERATE_RET __board_register_button(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(BUTTON_NAME_2)
    BUTTON_GPIO_CFG_T button_hw_cfg = {
        .pin                = BOARD_BUTTON_PIN,
        .level              = BOARD_POWER_KEY_ACTIVE_LV,
        .mode               = BUTTON_TIMER_SCAN_MODE,
        .pin_type.gpio_pull = TUYA_GPIO_PULLUP,
    };

    TUYA_CALL_ERR_RETURN(tdd_gpio_button_register(BUTTON_NAME_2, &button_hw_cfg));
#endif

    /* A100 AI key on GPIO47. */
#if defined(BUTTON_NAME)
    BUTTON_GPIO_CFG_T button2_hw_cfg = {
        .pin                = BOARD_BUTTON2_PIN,
        .level              = BOARD_AI_KEY_ACTIVE_LV,
        .mode               = BUTTON_TIMER_SCAN_MODE,
        .pin_type.gpio_pull = TUYA_GPIO_PULLUP,
    };

    TUYA_CALL_ERR_RETURN(tdd_gpio_button_register(BUTTON_NAME, &button2_hw_cfg));
#endif

    return rt;
}

static OPERATE_RET __board_register_display(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(DISPLAY_NAME)
    DISP_QSPI_DEVICE_CFG_T display_cfg;

    memset(&display_cfg, 0, sizeof(DISP_QSPI_DEVICE_CFG_T));

    display_cfg.width     = BOARD_LCD_WIDTH;
    display_cfg.height    = BOARD_LCD_HEIGHT;
    display_cfg.x_offset  = BOARD_LCD_X_OFFSET;
    display_cfg.y_offset  = BOARD_LCD_Y_OFFSET;
    display_cfg.pixel_fmt = BOARD_LCD_PIXELS_FMT;
    display_cfg.rotation  = BOARD_LCD_ROTATION;

    display_cfg.port    = BOARD_LCD_QSPI_PORT;
    display_cfg.spi_clk = BOARD_LCD_QSPI_CLK;
    display_cfg.rst_pin = BOARD_LCD_RST_PIN;

    display_cfg.bl.type              = BOARD_LCD_BL_TYPE;
    display_cfg.bl.pwm.id            = BOARD_LCD_BL_PWM_ID;
    display_cfg.bl.pwm.cfg.frequency = 1000;
    display_cfg.bl.pwm.cfg.duty      = 10000; /* 0-10000 */

    display_cfg.power.pin = BOARD_LCD_POWER_PIN;

    TUYA_CALL_ERR_RETURN(tdd_disp_qspi_jd9855_register(DISPLAY_NAME, &display_cfg));

    /* CST816X touch controller, share DISPLAY_NAME as TDL device binding */
    TDD_TP_CST816X_INFO_T tp_cfg = {
        .rst_pin  = BOARD_TP_RST_PIN,
        .intr_pin = TUYA_GPIO_NUM_MAX, /* Poll CST816X independently of the IRQ pulse. */
        .i2c_cfg =
            {
                .port    = BOARD_TP_I2C_PORT,
                .scl_pin = BOARD_TP_I2C_SCL_PIN,
                .sda_pin = BOARD_TP_I2C_SDA_PIN,
            },
        .tp_cfg =
            {
                .x_max = BOARD_LCD_WIDTH,
                .y_max = BOARD_LCD_HEIGHT,
                .flags =
                    {
                        .mirror_x = 0,
                        .mirror_y = 0,
                        .swap_xy  = 0,
                    },
            },
    };

    TUYA_CALL_ERR_RETURN(tdd_tp_i2c_cst816x_register(DISPLAY_NAME, &tp_cfg));
#endif

    return rt;
}

/**
 * @brief Registers all the hardware peripherals on the board.
 *
 * @return OPERATE_RET OPRT_OK on success, error code otherwise.
 */
OPERATE_RET board_register_hardware(void)
{
    OPERATE_RET rt = OPRT_OK;

    TUYA_CALL_ERR_LOG(__board_register_audio());

    TUYA_CALL_ERR_LOG(__board_register_button());

    TUYA_CALL_ERR_LOG(__board_register_display());
#if ENABLE_POWER
    TUYA_CALL_ERR_LOG(a100_register_power());
#endif

    return rt;
}
