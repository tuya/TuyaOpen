/**
 * @file board_com_api.c
 * @brief Board hardware registration for GD32H77EI DESK BUDDY.
 *
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */

#include "board_com_api.h"
#include <stdbool.h>
#include "tdd_power_deskbuddy.h"
#include "tal_api.h"
#include "gd32h77x_78x.h"
#include "tkl_gpio.h"
#include "tkl_pinmux.h"
#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1)
#include "tdd_disp_st77916.h"
#endif
#include "tdd_audio_ty_uart.h"
#include "tdd_button_gpio.h"
#include "tdd_led_ws2812_gpio.h"
#define BOARD_LCD_WIDTH                 360U
#define BOARD_LCD_HEIGHT                360U
#define BOARD_LCD_QSPI_PORT             TUYA_QSPI_NUM_0
#define BOARD_LCD_QSPI_CLK_HZ            46875000U
#define BOARD_LCD_CS_PIN                TUYA_GPIO_NUM_36 /* PC4 */
#define BOARD_LCD_RST_PIN               TUYA_GPIO_NUM_94 /* PF14 */
#define BOARD_LCD_BL_PIN                TUYA_GPIO_NUM_118 /* PH6 */
#define BOARD_LCD_SCK_PIN               TUYA_GPIO_NUM_76  /* PE12 */
#define BOARD_LCD_IO0_PIN               TUYA_GPIO_NUM_78  /* PE14 */
#define BOARD_LCD_IO1_PIN               TUYA_GPIO_NUM_77  /* PE13 */
#define BOARD_LCD_IO2_PIN               TUYA_GPIO_NUM_73  /* PE9 */
#define BOARD_LCD_IO3_PIN               TUYA_GPIO_NUM_74  /* PE10 */
#define BOARD_LCD_DCX_PIN               TUYA_GPIO_NUM_117 /* PH5, held high */
#define BOARD_LCD_TE_PIN                TUYA_GPIO_NUM_79  /* PE15, input only */
#define BOARD_FLASH_LED_PIN             TUYA_GPIO_NUM_71 /* PE7, WS2812 data */
#define BOARD_LCD_BL_PWM_ID             TUYA_PWM_NUM_0
#define BOARD_LCD_BL_PWM_FREQ_HZ        20000U
#define BOARD_LCD_BL_PWM_CYCLE          10000U

/* Voice module UART2 is cross-connected to GD32 UART3:
 * voice TX -> PD0/UART3_RX, voice RX <- PD1/UART3_TX. */
#define BOARD_AUDIO_UART_PORT          TUYA_UART_NUM_3
#define BOARD_AUDIO_UART_RX_PIN        TUYA_GPIO_NUM_48 /* PD0 */
#define BOARD_AUDIO_UART_TX_PIN        TUYA_GPIO_NUM_49 /* PD1 */
#define BOARD_AUDIO_SPK_FLOW_PIN       TUYA_GPIO_NUM_15 /* PA15 */
#define BOARD_AUDIO_BAUDRATE           1000000U

#define BOARD_POWER_HOLD_PIN            TUYA_GPIO_NUM_45 /* PC13, active high */
#define BOARD_POWER_KEY_PIN             TUYA_GPIO_NUM_0  /* PA0, active high */

#if defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1)
#define BOARD_BUTTON_PIN                TUYA_GPIO_NUM_0   /* PA0 */
#endif

#if defined(ENABLE_ENCODER) && (ENABLE_ENCODER == 1)
#include "tdd_encoder_gpio.h"

#define BOARD_ENCODER_A_PIN             TUYA_GPIO_NUM_121 /* PH9 */
#define BOARD_ENCODER_B_PIN             TUYA_GPIO_NUM_28  /* PB12 */
#define BOARD_ENCODER_BUTTON_PIN        TUYA_GPIO_NUM_0   /* PA0 */
#endif

#if defined(ENABLE_MOTION) && (ENABLE_MOTION == 1)
#include "tdd_motion_sc7a20.h"

#define BOARD_MOTION_I2C_PORT           TUYA_I2C_NUM_2
#define BOARD_MOTION_I2C_SCL_PIN        TUYA_GPIO_NUM_119 /* PH7 */
#define BOARD_MOTION_I2C_SDA_PIN        TUYA_GPIO_NUM_120 /* PH8 */
#define BOARD_MOTION_INT1_PIN           TUYA_GPIO_NUM_92  /* PF12 */
#define BOARD_MOTION_I2C_ADDR           0x19U
#define BOARD_MOTION_I2C_SPEED_HZ       100000U
#endif

#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && \
    defined(ENABLE_DVP) && (ENABLE_DVP == 1)
#include "tdd_camera_ov5640.h"

#define BOARD_CAMERA_CN3_I2C_PORT   TUYA_I2C_NUM_2
#define BOARD_CAMERA_CN4_I2C_PORT   TUYA_I2C_NUM_3
#define BOARD_CAMERA_CN3_I2C_SCL    TUYA_GPIO_NUM_119 /* PH7 */
#define BOARD_CAMERA_CN3_I2C_SDA    TUYA_GPIO_NUM_120 /* PH8 */
#define BOARD_CAMERA_CN4_I2C_SCL    TUYA_GPIO_NUM_60  /* PD12 */
#define BOARD_CAMERA_CN4_I2C_SDA    TUYA_GPIO_NUM_61  /* PD13 */
#define BOARD_CAMERA_CN3_RST_PIN    TUYA_GPIO_NUM_98 /* PG2 */
#define BOARD_CAMERA_CN4_RST_PIN    TUYA_GPIO_NUM_10 /* PA10 */
#define BOARD_CAMERA_PWR_PIN        TUYA_GPIO_NUM_101 /* PG5 */


#endif

#if defined(ENABLE_TP) && (ENABLE_TP == 1)
#include "tdd_tp_cst816x.h"

#define BOARD_TP_I2C_PORT            TUYA_I2C_NUM_2
#define BOARD_TP_I2C_SCL_PIN         TUYA_GPIO_NUM_119 /* PH7 */
#define BOARD_TP_I2C_SDA_PIN         TUYA_GPIO_NUM_120 /* PH8 */
#define BOARD_TP_RST_PIN             TUYA_GPIO_NUM_115 /* PH3 */
#define BOARD_TP_INTR_PIN            TUYA_GPIO_NUM_116 /* PH4 */
#define BOARD_TP_WIDTH               360U
#define BOARD_TP_HEIGHT              360U
#endif

#if defined(DESK_BUDDY_AUDIO_PLAYBACK_PCM) && \
    (DESK_BUDDY_AUDIO_PLAYBACK_PCM == 1)
#define BOARD_AUDIO_PLAYBACK_FORMAT    TDL_AUDIO_FRAME_FORMAT_PCM
#define BOARD_AUDIO_PLAYBACK_FRAME_MS  20U
#else
#define BOARD_AUDIO_PLAYBACK_FORMAT    TDL_AUDIO_FRAME_FORMAT_MP3
#define BOARD_AUDIO_PLAYBACK_FRAME_MS  0U
#endif

static OPERATE_RET __board_register_audio(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(AUDIO_CODEC_NAME)
    const TDD_AUDIO_TY_UART_CFG_T audio_cfg = {
        .uart_port = BOARD_AUDIO_UART_PORT,
        .spk_flow_pin = BOARD_AUDIO_SPK_FLOW_PIN,
        .spk_flow_active_level = TUYA_GPIO_LEVEL_HIGH,
        .baudrate = BOARD_AUDIO_BAUDRATE,
        .boot_delay_ms = 300U,
        .default_volume = 50U,
        .mic_gain_db = 26U,
        .capture = {
            .format = TDL_AUDIO_FRAME_FORMAT_PCM,
            .sample_rate = 16000U,
            .sample_ch_num = 1U,
            .sample_bits = 16U,
            .sample_tm_ms = 20U,
            .max_payload_size = 640U,
        },
        .playback = {
            .format = BOARD_AUDIO_PLAYBACK_FORMAT,
            .sample_rate = 16000U,
            .sample_ch_num = 1U,
            .sample_bits = 16U,
            .sample_tm_ms = BOARD_AUDIO_PLAYBACK_FRAME_MS,
            .max_payload_size = 1024U,
        },
    };

    TUYA_CALL_ERR_RETURN(tkl_io_pinmux_config(BOARD_AUDIO_UART_RX_PIN,
                                               TUYA_UART3_RX));
    TUYA_CALL_ERR_RETURN(tkl_io_pinmux_config(BOARD_AUDIO_UART_TX_PIN,
                                               TUYA_UART3_TX));
    rt = tdd_audio_ty_uart_register(AUDIO_CODEC_NAME, &audio_cfg);
    if (rt == OPRT_OK) {
        PR_NOTICE("Tuya UART audio registered: UART3 PD0/PD1, SPK flow PA15");
    }
#endif

    return rt;
}

static OPERATE_RET __board_register_display(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(DISPLAY_NAME)
    TUYA_GPIO_BASE_CFG_T bl_off_cfg = {
        .mode = TUYA_GPIO_PUSH_PULL,
        .direct = TUYA_GPIO_OUTPUT,
        .level = TUYA_GPIO_LEVEL_LOW,
    };
    TUYA_GPIO_BASE_CFG_T dcx_cfg = {
        .mode = TUYA_GPIO_PUSH_PULL,
        .direct = TUYA_GPIO_OUTPUT,
        .level = TUYA_GPIO_LEVEL_HIGH,
    };
    DISP_QSPI_DEVICE_CFG_T display_cfg = {
        .width = BOARD_LCD_WIDTH,
        .height = BOARD_LCD_HEIGHT,
        .x_offset = 0U,
        .y_offset = 0U,
        .pixel_fmt = TUYA_PIXEL_FMT_RGB565,
        .rotation = TUYA_DISPLAY_ROTATION_90,
        .rst_pin = BOARD_LCD_RST_PIN,
        .cs_pin = BOARD_LCD_CS_PIN,
        .port = BOARD_LCD_QSPI_PORT,
        .spi_clk = BOARD_LCD_QSPI_CLK_HZ,
        .mode = TUYA_QSPI_MODE0,
        .data_lines = TUYA_QSPI_4WIRE,
        .te_pin = BOARD_LCD_TE_PIN,
        .te_active_level = TUYA_GPIO_LEVEL_HIGH,
        .bl = {
            .type = TUYA_DISP_BL_TP_PWM,
            .pwm = {
                .id = BOARD_LCD_BL_PWM_ID,
                .cfg = {
                    .frequency = BOARD_LCD_BL_PWM_FREQ_HZ,
                    .duty = 0U,
                    .cycle = BOARD_LCD_BL_PWM_CYCLE,
                    .polarity = TUYA_PWM_POSITIVE,
                    .count_mode = TUYA_PWM_CNT_UP,
                },
            },
        },
        .power = {
            .pin = TUYA_GPIO_NUM_MAX,
            .active_level = TUYA_GPIO_LEVEL_HIGH,
        },
        .use_dma = true,
#if defined(LVGL_VERSION_9) && LVGL_VERSION_9 && defined(ENABLE_LVGL_PARTIAL_FLUSH) && ENABLE_LVGL_PARTIAL_FLUSH
        .te_sync_enable = true,
        .te_sync_on_refresh = true,
#endif
        .te_wait_div = 1U,
    };

    const TUYA_MUL_PIN_CFG_T lcd_pins[] = {
        {BOARD_LCD_SCK_PIN, TUYA_QSPI0_SCK},
        {BOARD_LCD_IO0_PIN, TUYA_QSPI0_IO0},
        {BOARD_LCD_IO1_PIN, TUYA_QSPI0_IO1},
        {BOARD_LCD_IO2_PIN, TUYA_QSPI0_IO2},
        {BOARD_LCD_IO3_PIN, TUYA_QSPI0_IO3},
        {BOARD_LCD_BL_PIN,  TUYA_PWM0},
    };

    /* Keep PH6 low until the startup screen is ready. */
    rt = tkl_gpio_init(BOARD_LCD_BL_PIN, &bl_off_cfg);
    if (rt != OPRT_OK) {
        return rt;
    }
    rt = tkl_gpio_init(BOARD_LCD_DCX_PIN, &dcx_cfg);
    if (rt != OPRT_OK) {
        return rt;
    }

    /* TKL updates its routing table before the display opens the bus. */
    for (uint32_t i = 0U; i < sizeof(lcd_pins) / sizeof(lcd_pins[0]); ++i) {
        rt = tkl_io_pinmux_config(lcd_pins[i].pin, lcd_pins[i].pin_func);
        if (rt != OPRT_OK) {
            return rt;
        }
    }
    PR_DEBUG("LCD R48: ST77916 360x360 rotation=90 Mode0 1-1-4; CS=PC4 RST=PF14 BL=PH6/PWM0");
    rt = tdd_disp_qspi_st77916_register(DISPLAY_NAME, &display_cfg);
#endif

    return rt;
}


static OPERATE_RET __board_register_tp(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_TP) && (ENABLE_TP == 1) && defined(DISPLAY_NAME)
    TDD_TP_CST816X_INFO_T tp_cfg = {
        .rst_pin = BOARD_TP_RST_PIN,
        .intr_pin = BOARD_TP_INTR_PIN,
        .i2c_cfg = {
            .port = BOARD_TP_I2C_PORT,
            .scl_pin = BOARD_TP_I2C_SCL_PIN,
            .sda_pin = BOARD_TP_I2C_SDA_PIN,
        },
        .tp_cfg = {
            .x_max = BOARD_TP_WIDTH,
            .y_max = BOARD_TP_HEIGHT,
            .flags = {
                .swap_xy = 0,
                .mirror_x = 0,
                .mirror_y = 0,
            },
        },
    };

    PR_DEBUG("Touch: CST816x I2C2 RST=PH3, %s; display rotation provides coordinate mapping",
             BOARD_TP_INTR_PIN < TUYA_GPIO_NUM_MAX ? "PH4/EXTI4 falling edge" : "I2C polling");
    rt = tdd_tp_i2c_cst816x_register(DISPLAY_NAME, &tp_cfg);
#endif

    return rt;
}


static OPERATE_RET __board_register_encoder(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_ENCODER) && (ENABLE_ENCODER == 1) && defined(ENCODER_NAME)
    TDD_ENCODER_GPIO_CFG_T encoder_cfg = {
        .pin_a = BOARD_ENCODER_A_PIN,
        .pin_b = BOARD_ENCODER_B_PIN,
        .pin_button = BOARD_ENCODER_BUTTON_PIN,
        .pin_mode = TUYA_GPIO_PULLDOWN,
        .button_pin_mode = TUYA_GPIO_FLOATING,
        .button_active_level = TUYA_GPIO_LEVEL_HIGH,
        .button_enabled = true,
        .debounce_ms = 20U,
        .steps_per_detent = 4U,
        .reverse = true,
        .irq_enabled = false,
    };

    rt = tdd_encoder_gpio_register(ENCODER_NAME, &encoder_cfg);
    PR_DEBUG("Encoder: PH9/A PB12/B pulldown; PA0 button HIGH, no pulls, 20ms debounce");
#endif

    return rt;
}


static OPERATE_RET __board_register_button(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1) && defined(BUTTON_NAME)
    BUTTON_GPIO_CFG_T button_cfg = {0};

    button_cfg.pin = BOARD_BUTTON_PIN;
    button_cfg.level = TUYA_GPIO_LEVEL_HIGH;
    button_cfg.mode = BUTTON_TIMER_SCAN_MODE;
    button_cfg.pin_type.gpio_pull = TUYA_GPIO_PULLDOWN;

    rt = tdd_gpio_button_register(BUTTON_NAME, &button_cfg);
    if (rt == OPRT_OK) {
        PR_NOTICE("Desk Buddy button registered as %s on PA0", BUTTON_NAME);
    }
#endif

    return rt;
}

static OPERATE_RET __board_register_motion(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_MOTION_SC7A20) && (ENABLE_MOTION_SC7A20 == 1) && defined(MOTION_NAME)
    TDD_MOTION_I2C_CFG_T motion_cfg = {
        .port = BOARD_MOTION_I2C_PORT,
        .scl_pin = BOARD_MOTION_I2C_SCL_PIN,
        .sda_pin = BOARD_MOTION_I2C_SDA_PIN,
        .addr = BOARD_MOTION_I2C_ADDR,
        .speed_hz = BOARD_MOTION_I2C_SPEED_HZ,
        .int1_pin = BOARD_MOTION_INT1_PIN,
        .int1_active_level = TUYA_GPIO_LEVEL_HIGH,
        .int1_enabled = true,
    };

    rt = tdd_motion_sc7a20_register(MOTION_NAME, &motion_cfg);
#endif

    return rt;
}

#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && defined(ENABLE_DVP) && (ENABLE_DVP == 1)
static OPERATE_RET __board_register_camera_one(char *name, TUYA_I2C_NUM_E i2c_port,
                                               TUYA_GPIO_NUM_E scl_pin,
                                               TUYA_GPIO_NUM_E sda_pin,
                                               TUYA_GPIO_NUM_E rst_pin)
{
    TDD_DVP_SR_USR_CFG_T camera_cfg = {
        .pwr = {
            .pin = BOARD_CAMERA_PWR_PIN,
            .active_level = TUYA_GPIO_LEVEL_HIGH,
        },
        .rst = {
            .pin = rst_pin,
            .active_level = TUYA_GPIO_LEVEL_LOW,
        },
        .i2c = {
            .port = i2c_port,
            .clk = scl_pin,
            .sda = sda_pin,
        },
        .clk = 25000000U,
    };

    PR_NOTICE("register camera %s", name);
    return tdd_camera_dvp_ov5640_register(name, &camera_cfg);
}


#endif

static OPERATE_RET __board_register_camera(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_CAMERA) && (ENABLE_CAMERA == 1) && \
    defined(ENABLE_DVP) && (ENABLE_DVP == 1)
    /* H77EI routes DVP D5 to PB6 and PIXCLK to PE3. */
    TUYA_CALL_ERR_RETURN(tkl_io_pinmux_config(TUYA_GPIO_NUM_22, TUYA_DVP0_D5)); /* PB6 */
    TUYA_CALL_ERR_RETURN(tkl_io_pinmux_config(TUYA_GPIO_NUM_67, TUYA_DVP0_PIXCLK)); /* PE3 */

    TUYA_GPIO_BASE_CFG_T reset_held = {
        .direct = TUYA_GPIO_OUTPUT,
        .level = TUYA_GPIO_LEVEL_LOW,
    };

    /* CN3/CN4 share DVP and PWDN. Keep both sensors in reset and release only
     * the device selected by its reset callback when it is opened. */
    tkl_gpio_init(BOARD_CAMERA_CN3_RST_PIN, &reset_held);
    tkl_gpio_init(BOARD_CAMERA_CN4_RST_PIN, &reset_held);

    rt = __board_register_camera_one(CAMERA_NAME, BOARD_CAMERA_CN3_I2C_PORT,
                                     BOARD_CAMERA_CN3_I2C_SCL,
                                     BOARD_CAMERA_CN3_I2C_SDA,
                                     BOARD_CAMERA_CN3_RST_PIN);
    if (rt != OPRT_OK) {
        return rt;
    }

#if defined(ENABLE_CAMERA_2) && (ENABLE_CAMERA_2 == 1)
    rt = __board_register_camera_one(CAMERA_NAME_2, BOARD_CAMERA_CN4_I2C_PORT,
                                     BOARD_CAMERA_CN4_I2C_SCL,
                                     BOARD_CAMERA_CN4_I2C_SDA,
                                     BOARD_CAMERA_CN4_RST_PIN);
#endif
#endif

    return rt;
}

static OPERATE_RET __board_register_power(void)
{
    static const TDD_POWER_DESKBUDDY_CFG_T cfg = {
        .adc_num = TUYA_ADC_NUM_2,
        .adc_ch = 8U, /* PF6, ADC2_IN8 */
        .ref_mv = 3300U,
        .samples = 4U,
        .divider_ratio = 2.0f,
        .charge_pin = TUYA_GPIO_NUM_68, /* PE4 */
        .charge_active = TUYA_GPIO_LEVEL_LOW,
#if defined(ENABLE_DESK_BUDDY_POWER_CONTROL) && ENABLE_DESK_BUDDY_POWER_CONTROL
        .power_hold_pin = BOARD_POWER_HOLD_PIN,
        .power_hold_on_level = TUYA_GPIO_LEVEL_HIGH,
        .power_hold_off_level = TUYA_GPIO_LEVEL_LOW,
#else
        .power_hold_pin = TUYA_GPIO_NUM_MAX,
#endif
        .info = {
            .battery = {
                .v_full_mv = 4200U,
                .v_empty_mv = 3300U,
                .v_low_mv = 3500U,
                .v_critical_mv = 3300U,
            },
        },
    };

    return tdd_power_deskbuddy_register(POWER_NAME, &cfg);
}

static OPERATE_RET __board_register_ws2812(void)
{
    const TUYA_GPIO_BASE_CFG_T idle_cfg = {
        .mode = TUYA_GPIO_PUSH_PULL,
        .direct = TUYA_GPIO_OUTPUT,
        .level = TUYA_GPIO_LEVEL_LOW,
    };
    const TDD_LED_WS2812_GPIO_CHAIN_CFG_T chain_cfg = {
        .pin = BOARD_FLASH_LED_PIN,
        .cpu_hz = SystemCoreClock,
        .pixel_count = 2U,
        .order = TDD_LED_WS2812_GPIO_ORDER_GRB,
    };
    const TDD_LED_WS2812_GPIO_PIXEL_CFG_T pixel0_cfg = {
        .pixel_index = 0U,
        .red = 64U,
        .green = 64U,
        .blue = 64U,
    };
    const TDD_LED_WS2812_GPIO_PIXEL_CFG_T pixel1_cfg = {
        .pixel_index = 1U,
        .red = 64U,
        .green = 64U,
        .blue = 64U,
    };
    TDD_LED_WS2812_GPIO_CHAIN_T *chain = NULL;
    OPERATE_RET rt;

    rt = tkl_gpio_init(BOARD_FLASH_LED_PIN, &idle_cfg);
    if (rt != OPRT_OK) return rt;

    chain = tdd_led_ws2812_gpio_chain_create(&chain_cfg);
    if (chain == NULL) return OPRT_MALLOC_FAILED;

    rt = tdd_led_ws2812_gpio_register(chain, BOARD_FLASH_LED_NAME, &pixel0_cfg);
    if (rt != OPRT_OK) return rt;
    return tdd_led_ws2812_gpio_register(chain, BOARD_FLASH_LED_NAME_2, &pixel1_cfg);
}

#if defined(ENABLE_DESK_BUDDY_POWER_CONTROL) && ENABLE_DESK_BUDDY_POWER_CONTROL
enum {
    BOARD_POWER_KEY_DEBOUNCE_MS = 20,
    BOARD_POWER_ON_HOLD_MS = 5000,
};

static bool __board_power_key_pressed(void)
{
    TUYA_GPIO_LEVEL_E level;
    return tkl_gpio_read(BOARD_POWER_KEY_PIN, &level) == OPRT_OK &&
           level == TUYA_GPIO_LEVEL_HIGH;
}

static bool __board_power_key_held(uint32_t now_ms, bool sampled)
{
    static bool raw_pressed;
    static bool pressed;
    static uint32_t changed_at;
    static uint32_t pressed_at;

    if (sampled != raw_pressed) {
        raw_pressed = sampled;
        changed_at = now_ms;
    }
    if (sampled != pressed && now_ms - changed_at >= BOARD_POWER_KEY_DEBOUNCE_MS) {
        pressed = sampled;
        if (pressed) {
            pressed_at = changed_at;
            PR_NOTICE("[POWER] PA0 debounced press");
        } else {
            PR_NOTICE("[POWER] PA0 debounced release after %u ms",
                      (unsigned)(now_ms - pressed_at));
        }
    }
    return pressed && raw_pressed && now_ms - pressed_at >= BOARD_POWER_ON_HOLD_MS;
}
#endif

OPERATE_RET board_power_start(void)
{
#if defined(ENABLE_DESK_BUDDY_POWER_CONTROL) && ENABLE_DESK_BUDDY_POWER_CONTROL
    const TUYA_RESET_REASON_E reason = tal_system_get_reset_reason(NULL);
    const bool wait_for_press = reason != TUYA_RESET_REASON_SOFTWARE &&
                                reason != TUYA_RESET_REASON_HW_WDOG;
    const TUYA_GPIO_BASE_CFG_T hold_cfg = {
        .mode = TUYA_GPIO_PUSH_PULL,
        .direct = TUYA_GPIO_OUTPUT,
        .level = wait_for_press ? TUYA_GPIO_LEVEL_LOW : TUYA_GPIO_LEVEL_HIGH,
    };
    const TUYA_GPIO_BASE_CFG_T key_cfg = {
        .mode = TUYA_GPIO_PULLDOWN,
        .direct = TUYA_GPIO_INPUT,
        .level = TUYA_GPIO_LEVEL_NONE,
    };
    OPERATE_RET rt = tkl_gpio_init(BOARD_POWER_HOLD_PIN, &hold_cfg);
    if (rt != OPRT_OK) return rt;
    rt = tkl_gpio_init(BOARD_POWER_KEY_PIN, &key_cfg);
    if (rt != OPRT_OK) return rt;

    if (!wait_for_press) {
        PR_NOTICE("[POWER] Reset reason %d bypasses 5 s power-on gate", (int)reason);
        return OPRT_OK;
    }

    PR_NOTICE("[POWER] reset=%d PA0=%u; hold encoder for 5 s to start",
              (int)reason, (unsigned)__board_power_key_pressed());
    bool last_level = false;
    uint32_t last_level_log = (uint32_t)tal_system_get_millisecond();
    for (;;) {
        uint32_t now = (uint32_t)tal_system_get_millisecond();
        bool level = __board_power_key_pressed();
        if (level != last_level) {
            last_level = level;
            last_level_log = now;
            PR_NOTICE("[POWER] PA0 level changed: %u", (unsigned)level);
        } else if (now - last_level_log >= 1000U) {
            last_level_log = now;
            PR_NOTICE("[POWER] wait: PA0=%u", (unsigned)level);
        }
        if (__board_power_key_held(now, level)) break;
        tal_system_sleep(10U);
    }
    rt = tkl_gpio_write(BOARD_POWER_HOLD_PIN, TUYA_GPIO_LEVEL_HIGH);
    if (rt != OPRT_OK) return rt;
    PR_NOTICE("[POWER] PC13 high; release encoder to arm shutdown");
    return OPRT_OK;
#else
    return OPRT_OK;
#endif
}

OPERATE_RET board_register_hardware(void)
{
    OPERATE_RET rt = OPRT_OK;

    /* Keep the WS2812 data line low before the LED driver is opened. */
    rt = __board_register_ws2812();
    if (rt != OPRT_OK) {
        return rt;
    }

    /* CH9114 channel 1 is wired to USART0 PF4/PF5. Keep the TKL chat UART
     * on the same route as the platform console; PA10 is camera reset here. */
    TUYA_CALL_ERR_RETURN(tkl_io_pinmux_config(TUYA_GPIO_NUM_84, TUYA_UART0_TX));
    TUYA_CALL_ERR_RETURN(tkl_io_pinmux_config(TUYA_GPIO_NUM_85, TUYA_UART0_RX));

    rt = __board_register_power();
    if (rt != OPRT_OK) {
        return rt;
    }

    rt = __board_register_audio();
    if (rt != OPRT_OK) {
        return rt;
    }

    rt = __board_register_display();
    if (rt != OPRT_OK) {
        PR_ERR("LCD registration failed: %d", rt);
        return rt;
    }

    rt = __board_register_tp();
    if (rt != OPRT_OK) {
        return rt;
    }

    rt = __board_register_camera();
    if (rt != OPRT_OK) {
        return rt;
    }

    rt = __board_register_button();
    if (rt != OPRT_OK) {
        return rt;
    }

    rt = __board_register_encoder();
    if (rt != OPRT_OK) {
        return rt;
    }

    rt = __board_register_motion();
    if (rt != OPRT_OK) {
        return rt;
    }

    return rt;
}
