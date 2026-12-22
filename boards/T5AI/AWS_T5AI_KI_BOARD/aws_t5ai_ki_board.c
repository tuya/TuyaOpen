/**
 * @file aws_t5ai_ki_board.c
 * @brief AWS_T5AI_KI_BOARD (T5AI-Core + Ki-board expansion board v0.3) hardware registration.
 * @version 0.1
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "board_com_api.h"

#include <string.h>
#include "tal_api.h"
#include "tkl_gpio.h"
#include "tkl_adc.h"

#include "tdd_audio.h"
#include "tdd_led_gpio.h"
#include "tdd_button_gpio.h"
#include "tdd_disp_st7789.h"
#include "tdd_pixel_ws2812.h"
#include "tdd_pixel_type.h"
#include "tdd_power_soc.h"

/***********************************************************
************************macro define************************
***********************************************************/
#define ENC_DEBOUNCE_MS      2U
#define ENC_SCAN_INTERVAL_MS 2U
#define ENC_TASK_STACK_SIZE  1536U

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef struct {
    TUYA_GPIO_LEVEL_E stable;
    TUYA_GPIO_LEVEL_E candidate;
    uint32_t          candidate_since;
} enc_phase_t;

/***********************************************************
***********************variable define**********************
***********************************************************/
/*
 * v0.3 12P T280C7-C12-26 (ST7789P3) hardware-verified init sequence:
 * INVON is required (INVOFF bit-inverts colours on this panel); MADCTL = 0xA0
 * configures upright 320x240 landscape.
 */
static const uint8_t s_st7789_init_seq[] = {
    1,  100, ST7789_SWRESET,
    1,  50,  ST7789_SLPOUT,
    2,  10,  ST7789_COLMOD,    0x55,
    2,  0,   ST7789_VCMOFSET,  0x1a,
    6,  0,   ST7789_PORCTRL,   0x0c, 0x0c, 0x00, 0x33, 0x33,
    1,  0,   ST7789_INVON,
    2,  0,   ST7789_GCTRL,     0x56,
    2,  0,   ST7789_VCOMS,     0x18,
    2,  0,   ST7789_LCMCTRL,   0x2c,
    2,  0,   ST7789_VDVVRHEN,  0x01,
    2,  0,   ST7789_VRHS,      0x1f,
    2,  0,   ST7789_VDVSET,    0x20,
    2,  0,   ST7789_FRCTR2,    0x0f,
    3,  0,   ST7789_PWCTRL1,   0xa6, 0xa1,
    2,  0,   ST7789_PWCTRL2,   0x03,
    2,  0,   ST7789_MADCTL,    BOARD_LCD_MADCTL,
    15, 0,   ST7789_PVGAMCTRL, 0xd0, 0x0d, 0x14, 0x0b, 0x0b, 0x07, 0x3a, 0x44, 0x50, 0x08, 0x13, 0x13, 0x2d, 0x32,
    15, 0,   ST7789_NVGAMCTRL, 0xd0, 0x0d, 0x14, 0x0b, 0x0b, 0x07, 0x3a, 0x44, 0x50, 0x08, 0x13, 0x13, 0x2d, 0x32,
    1,  0,   ST7789_SPI2EN,
    1,  10,  ST7789_INVON,
    1,  10,  ST7789_DISPON,
    0,
};

/* Logical index (0..5 = K1..K6, 6 = EC11) -> physical index in the 7-LED WS2812 chain */
static const uint8_t s_ws2812_chain_map[BOARD_WS2812_COUNT] = {0U, 1U, 2U, 4U, 3U, 5U, 6U};
static bool          s_ws2812_pwr_inited = false;

/* Battery ADC & charger config (T5AI-Core V1.0.1: P28 = ADC4, P38 = CHG_DET_N) */
static const TDD_POWER_ADC_BATTERY_T s_battery = {
    .adc_num       = BOARD_BAT_ADC_PORT,
    .adc_ch        = BOARD_BAT_ADC_CH,
    .divider_ratio = BOARD_BAT_DIVIDER_RATIO,
    .samples       = 16,
};

static const TDD_POWER_GPIO_CHARGER_T s_charger = {
    .chrg_pin     = BOARD_BAT_CHRG_PIN,
    .chrg_active  = BOARD_BAT_CHRG_ACTIVE_LV,
    .stdby_pin    = TDD_POWER_PIN_NONE,
    .stdby_active = TUYA_GPIO_LEVEL_HIGH,
};

/* 1S Li-ion 3.0..4.2 V OCV->SOC table */
static const TDL_POWER_OCV_PT_T s_ocv_curve[] = {
    {3000, 0},  {3120, 10}, {3240, 20}, {3360, 30}, {3480, 40}, {3600, 50},
    {3720, 60}, {3840, 70}, {3960, 80}, {4080, 90}, {4200, 100},
};

/* EC11 quadrature Gray-code transition table (4 quarter-steps per mechanical detent) */
static const int8_t s_quad_table[16] = {
    0, -1, +1,  0,
   +1,  0,  0, -1,
   -1,  0,  0, +1,
    0, +1, -1,  0,
};

static MUTEX_HANDLE     s_enc_mutex     = NULL;
static THREAD_HANDLE    s_enc_thread    = NULL;
static enc_phase_t      s_enc_a         = {0};
static enc_phase_t      s_enc_b         = {0};
static uint8_t          s_enc_code      = 0U;
static int32_t          s_enc_subcount  = 0;
static int32_t          s_enc_count     = 0;
static int32_t          s_enc_delta     = 0;
static BOARD_ENCODER_CB s_enc_cb        = NULL;
static void            *s_enc_cb_arg    = NULL;

/***********************************************************
***********************function define**********************
***********************************************************/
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

    cfg.ai_chn           = TKL_AI_0;
    cfg.sample_rate      = TKL_AUDIO_SAMPLE_16K;
    cfg.data_bits        = TKL_AUDIO_DATABITS_16;
    cfg.channel          = TKL_AUDIO_CHANNEL_MONO;
    cfg.spk_sample_rate  = TKL_AUDIO_SAMPLE_16K;
    cfg.spk_pin          = BOARD_SPEAKER_EN_PIN;
    cfg.spk_pin_polarity = TUYA_GPIO_LEVEL_LOW;

    TUYA_CALL_ERR_RETURN(tdd_audio_register(AUDIO_CODEC_NAME, cfg));
#endif

    return rt;
}

static OPERATE_RET __board_register_led(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(LED_NAME)
    TDD_LED_GPIO_CFG_T led_gpio = {
        .pin   = BOARD_LED_PIN,
        .level = BOARD_LED_ACTIVE_LV,
        .mode  = TUYA_GPIO_PUSH_PULL,
    };

    TUYA_CALL_ERR_RETURN(tdd_led_gpio_register(LED_NAME, &led_gpio));
#endif

    return rt;
}

static OPERATE_RET __board_register_display(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(DISPLAY_NAME)
    /* FPC pin7/TE is wired to P7 via 10k; keep P7 floating input so we never fight panel TE */
    TUYA_GPIO_BASE_CFG_T te_cfg = {
        .mode   = TUYA_GPIO_FLOATING,
        .direct = TUYA_GPIO_INPUT,
        .level  = TUYA_GPIO_LEVEL_HIGH,
    };
    (void)tkl_gpio_init(BOARD_LCD_TE_PIN, &te_cfg);

    DISP_SPI_DEVICE_CFG_T display_cfg;
    memset(&display_cfg, 0, sizeof(DISP_SPI_DEVICE_CFG_T));

    display_cfg.width     = BOARD_LCD_WIDTH;
    display_cfg.height    = BOARD_LCD_HEIGHT;
    display_cfg.pixel_fmt = TUYA_PIXEL_FMT_RGB565;
    display_cfg.rotation  = TUYA_DISPLAY_ROTATION_0;

    display_cfg.port      = BOARD_LCD_SPI_PORT;
    display_cfg.spi_clk   = BOARD_LCD_SPI_CLK;
    display_cfg.cs_pin    = BOARD_LCD_SPI_CS_PIN;
    display_cfg.dc_pin    = BOARD_LCD_SPI_DC_PIN;
    display_cfg.rst_pin   = BOARD_LCD_SPI_RST_PIN;

    display_cfg.bl.type              = TUYA_DISP_BL_TP_GPIO;
    display_cfg.bl.gpio.pin          = BOARD_LCD_BL_PIN;
    display_cfg.bl.gpio.active_level = BOARD_LCD_BL_ACTIVE_LV;

    display_cfg.power.pin          = BOARD_LCD_POWER_PIN;
    display_cfg.power.active_level = TUYA_GPIO_LEVEL_HIGH;

    TUYA_CALL_ERR_RETURN(tdd_disp_spi_st7789_set_init_seq(s_st7789_init_seq));
    TUYA_CALL_ERR_RETURN(tdd_disp_spi_st7789_register(DISPLAY_NAME, &display_cfg));
#endif

    return rt;
}

static OPERATE_RET __register_one_button(const char *name, TUYA_GPIO_NUM_E pin)
{
    BUTTON_GPIO_CFG_T cfg = {
        .pin                = pin,
        .level              = BOARD_KEY_ACTIVE_LV,
        .mode               = BUTTON_TIMER_SCAN_MODE,
        .pin_type.gpio_pull = TUYA_GPIO_PULLUP,
    };
    return tdd_gpio_button_register((char *)name, &cfg);
}

static OPERATE_RET __board_register_buttons(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1)
#if defined(BUTTON_NAME)
    TUYA_CALL_ERR_RETURN(__register_one_button(BUTTON_NAME, BOARD_KEY1_PIN));
#endif
#if defined(BUTTON_NAME_2)
    TUYA_CALL_ERR_RETURN(__register_one_button(BUTTON_NAME_2, BOARD_KEY2_PIN));
#endif
#if defined(BUTTON_NAME_3)
    TUYA_CALL_ERR_RETURN(__register_one_button(BUTTON_NAME_3, BOARD_KEY3_PIN));
#endif
#if defined(BUTTON_NAME_4)
    TUYA_CALL_ERR_RETURN(__register_one_button(BUTTON_NAME_4, BOARD_KEY4_PIN));
#endif
#if defined(BUTTON_NAME_5)
    TUYA_CALL_ERR_RETURN(__register_one_button(BUTTON_NAME_5, BOARD_KEY5_PIN));
#endif
#if defined(BUTTON_NAME_6)
    TUYA_CALL_ERR_RETURN(__register_one_button(BUTTON_NAME_6, BOARD_KEY6_PIN));
#endif
    /* Rotary encoder push switch (P22) and T5AI-Core onboard button (P29) */
    TUYA_CALL_ERR_RETURN(__register_one_button(BOARD_ENC_BUTTON_NAME, BOARD_ENC_SW_PIN));
    TUYA_CALL_ERR_RETURN(__register_one_button(BOARD_CORE_BUTTON_NAME, BOARD_CORE_BUTTON_PIN));
#endif

    return rt;
}

OPERATE_RET board_ws2812_power_set(bool enable)
{
    if (!s_ws2812_pwr_inited) {
        TUYA_GPIO_BASE_CFG_T pwr_cfg = {
            .mode   = TUYA_GPIO_PUSH_PULL,
            .direct = TUYA_GPIO_OUTPUT,
            .level  = enable ? TUYA_GPIO_LEVEL_HIGH : TUYA_GPIO_LEVEL_LOW,
        };
        OPERATE_RET rt = tkl_gpio_init(BOARD_WS2812_PWR_PIN, &pwr_cfg);
        if (rt != OPRT_OK) {
            return rt;
        }
        s_ws2812_pwr_inited = true;
    }
    return tkl_gpio_write(BOARD_WS2812_PWR_PIN, enable ? TUYA_GPIO_LEVEL_HIGH : TUYA_GPIO_LEVEL_LOW);
}

uint8_t board_ws2812_logical_to_phys(uint8_t logical_idx)
{
    if (logical_idx >= BOARD_WS2812_COUNT) {
        return logical_idx;
    }
    return s_ws2812_chain_map[logical_idx];
}

static OPERATE_RET __board_register_pixel_led(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_SPI) && (ENABLE_SPI == 1) && defined(ENABLE_LEDS_PIXEL) && (ENABLE_LEDS_PIXEL == 1)
    /* Enable 5V VDD_LED rail (P18) and allow rail to settle before WS2812 DIN activity */
    TUYA_CALL_ERR_LOG(board_ws2812_power_set(true));
    tal_system_sleep(5);

    const char *dev_name = "led_pixel";
#if defined(LEDS_PIXEL_NAME)
    dev_name = LEDS_PIXEL_NAME;
#endif

    PIXEL_DRIVER_CONFIG_T drv_cfg = {
        .port     = BOARD_WS2812_SPI_PORT,
        .line_seq = GRB_ORDER,
    };

    TUYA_CALL_ERR_RETURN(tdd_ws2812_driver_register((char *)dev_name, &drv_cfg));
#endif

    return rt;
}

static uint8_t __enc_phase_bit(const enc_phase_t *p)
{
    return (p->stable == TUYA_GPIO_LEVEL_HIGH) ? 1U : 0U;
}

static void __enc_phase_init(enc_phase_t *p, TUYA_GPIO_NUM_E pin)
{
    TUYA_GPIO_LEVEL_E lv = TUYA_GPIO_LEVEL_HIGH;
    (void)tkl_gpio_read(pin, &lv);
    p->stable          = lv;
    p->candidate       = lv;
    p->candidate_since = 0U;
}

static bool __enc_scan_phase(enc_phase_t *p, TUYA_GPIO_NUM_E pin, uint32_t now_ms)
{
    TUYA_GPIO_LEVEL_E raw = TUYA_GPIO_LEVEL_HIGH;
    if (tkl_gpio_read(pin, &raw) != OPRT_OK) {
        return false;
    }
    if (raw != p->candidate) {
        p->candidate       = raw;
        p->candidate_since = now_ms;
        return false;
    }
    if (raw == p->stable || (uint32_t)(now_ms - p->candidate_since) < ENC_DEBOUNCE_MS) {
        return false;
    }
    p->stable = raw;
    return true;
}

static void __enc_scan_task(void *arg)
{
    (void)arg;

    while (1) {
        uint32_t now_ms  = tal_system_get_millisecond();
        bool     changed = false;

        changed |= __enc_scan_phase(&s_enc_a, BOARD_ENC_A_PIN, now_ms);
        changed |= __enc_scan_phase(&s_enc_b, BOARD_ENC_B_PIN, now_ms);

        if (changed) {
            uint8_t new_code = (uint8_t)((__enc_phase_bit(&s_enc_a) << 1) | __enc_phase_bit(&s_enc_b));
            uint8_t idx      = (uint8_t)((s_enc_code << 2) | new_code);
            s_enc_subcount  += s_quad_table[idx & 0x0FU];
            s_enc_code       = new_code;

            int32_t steps = s_enc_subcount / 4;
            if (steps != 0) {
                s_enc_subcount -= steps * 4;

                BOARD_ENCODER_CB cb     = NULL;
                void            *cb_arg = NULL;
                int32_t          total  = 0;

                tal_mutex_lock(s_enc_mutex);
                s_enc_count += steps;
                s_enc_delta += steps;
                total  = s_enc_count;
                cb     = s_enc_cb;
                cb_arg = s_enc_cb_arg;
                tal_mutex_unlock(s_enc_mutex);

                if (cb != NULL) {
                    cb(steps, total, cb_arg);
                }
            }
        }

        tal_system_sleep(ENC_SCAN_INTERVAL_MS);
    }
}

static OPERATE_RET __board_register_encoder(void)
{
    OPERATE_RET rt = OPRT_OK;

    if (s_enc_thread != NULL) {
        return OPRT_OK;
    }

    /* EC11 A/B have external 10k pull-ups + RC filter on the board: configure floating input */
    TUYA_GPIO_BASE_CFG_T ab_cfg = {
        .mode   = TUYA_GPIO_FLOATING,
        .direct = TUYA_GPIO_INPUT,
        .level  = TUYA_GPIO_LEVEL_HIGH,
    };
    TUYA_CALL_ERR_RETURN(tkl_gpio_init(BOARD_ENC_A_PIN, &ab_cfg));
    TUYA_CALL_ERR_RETURN(tkl_gpio_init(BOARD_ENC_B_PIN, &ab_cfg));

    /* Ensure SW pin is readable even when ENABLE_BUTTON is disabled */
#if !(defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1))
    TUYA_GPIO_BASE_CFG_T sw_cfg = {
        .mode   = TUYA_GPIO_PULLUP,
        .direct = TUYA_GPIO_INPUT,
        .level  = TUYA_GPIO_LEVEL_HIGH,
    };
    TUYA_CALL_ERR_RETURN(tkl_gpio_init(BOARD_ENC_SW_PIN, &sw_cfg));
#endif

    __enc_phase_init(&s_enc_a, BOARD_ENC_A_PIN);
    __enc_phase_init(&s_enc_b, BOARD_ENC_B_PIN);
    s_enc_code     = (uint8_t)((__enc_phase_bit(&s_enc_a) << 1) | __enc_phase_bit(&s_enc_b));
    s_enc_subcount = 0;

    if (s_enc_mutex == NULL) {
        TUYA_CALL_ERR_RETURN(tal_mutex_create_init(&s_enc_mutex));
    }

    THREAD_CFG_T thrd_cfg = {
        .priority   = THREAD_PRIO_2,
        .stackDepth = ENC_TASK_STACK_SIZE,
        .thrdname   = "ki_enc",
    };
    TUYA_CALL_ERR_RETURN(tal_thread_create_and_start(&s_enc_thread, NULL, NULL, __enc_scan_task, NULL, &thrd_cfg));

    return rt;
}

int32_t board_encoder_get_count(void)
{
    if (s_enc_mutex == NULL) {
        return 0;
    }
    tal_mutex_lock(s_enc_mutex);
    int32_t val = s_enc_count;
    tal_mutex_unlock(s_enc_mutex);
    return val;
}

int32_t board_encoder_get_delta(void)
{
    if (s_enc_mutex == NULL) {
        return 0;
    }
    tal_mutex_lock(s_enc_mutex);
    int32_t d   = s_enc_delta;
    s_enc_delta = 0;
    tal_mutex_unlock(s_enc_mutex);
    return d;
}

bool board_encoder_is_pressed(void)
{
    TUYA_GPIO_LEVEL_E lv = TUYA_GPIO_LEVEL_HIGH;
    if (tkl_gpio_read(BOARD_ENC_SW_PIN, &lv) != OPRT_OK) {
        return false;
    }
    return (lv == BOARD_KEY_ACTIVE_LV);
}

void board_encoder_register_cb(BOARD_ENCODER_CB cb, void *user_data)
{
    if (s_enc_mutex != NULL) {
        tal_mutex_lock(s_enc_mutex);
        s_enc_cb     = cb;
        s_enc_cb_arg = user_data;
        tal_mutex_unlock(s_enc_mutex);
    } else {
        s_enc_cb     = cb;
        s_enc_cb_arg = user_data;
    }
}

static OPERATE_RET __board_register_power(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_POWER) && (ENABLE_POWER == 1) && defined(POWER_NAME)
    /*
     * T5AI tkl_adc.c sets vol_div = ADC_VOL_DIV_1 (1/1, no attenuation = 3x gain)
     * ONLY on channel 4 by default, whereas tdd_power_soc's T5 SARADC model
     * assumes the default 1/3 attenuation used by all other channels. Clear ch4's
     * override before tdd_power_soc_register() initializes ADC0.
     */
    ADC_IOCTL_DIV_RESIS_T adc_div = {
        .port    = BOARD_BAT_ADC_PORT,
        .channel = BOARD_BAT_ADC_CH,
        .data    = 0,
    };
    (void)tkl_adc_ioctl(ADC_DIV_RESIS, &adc_div);

    TDD_POWER_SOC_CFG_T soc_cfg = {
        .battery = &s_battery,
        .charger = &s_charger,
        .info = {
            .battery = {
                .v_full_mv     = 4200,
                .v_empty_mv    = 3000,
                .v_low_mv      = 3400,
                .v_critical_mv = 3300,
                .curve         = s_ocv_curve,
                .curve_cnt     = sizeof(s_ocv_curve) / sizeof(s_ocv_curve[0]),
            },
        },
    };

    TUYA_CALL_ERR_RETURN(tdd_power_soc_register(POWER_NAME, &soc_cfg));
#endif

    return rt;
}

OPERATE_RET board_register_hardware(void)
{
    OPERATE_RET rt = OPRT_OK;

    TUYA_CALL_ERR_LOG(__board_register_audio());
    TUYA_CALL_ERR_LOG(__board_register_led());
    TUYA_CALL_ERR_LOG(__board_register_display());
    TUYA_CALL_ERR_LOG(__board_register_buttons());
    TUYA_CALL_ERR_LOG(__board_register_pixel_led());
    TUYA_CALL_ERR_LOG(__board_register_encoder());
    TUYA_CALL_ERR_LOG(__board_register_power());

    return rt;
}
