#include "tuya_cloud_types.h"
#if BOARD_CHOICE_TUYA_T5AI_BOARD_JD9855
#include "tal_api.h"
#include "board_com_api.h"
#include "ai_chat_main.h"
#include "ai_mode_a100.h"
#include "tuya_iot.h"
#include "netmgr.h"
#include "tkl_gpio.h"
#include "tkl_sleep.h"
#include "tkl_wakeup.h"
#include "tkl_i2c.h"
#include "tkl_pinmux.h"
#include "tdl_display_manage.h"
#include "a100_input.h"
#include "a100_setup.h"

extern void a100_page_set(unsigned page);
static THREAD_HANDLE worker;
static const uint8_t shake_sound[] = {
#include "a100_shake.inc"
};

static bool sensor_write(uint8_t reg, uint8_t value)
{
    uint8_t bytes[] = {reg, value};
    return tkl_i2c_master_send(TUYA_I2C_NUM_1, 0x19, bytes, 2, TRUE) >= 0;
}

static bool sensor_read(uint8_t reg, uint8_t *data, unsigned len)
{
    return tkl_i2c_master_send(TUYA_I2C_NUM_1, 0x19, &reg, 1, FALSE) >= 0 &&
           tkl_i2c_master_receive(TUYA_I2C_NUM_1, 0x19, data, len, TRUE) >= 0;
}

static bool sensor_init(void)
{
    TUYA_IIC_BASE_CFG_T cfg = {.role = TUYA_IIC_MODE_MASTER, .speed = TUYA_IIC_BUS_SPEED_400K,
                               .addr_width = TUYA_IIC_ADDRESS_7BIT};
    tkl_io_pinmux_config(TUYA_GPIO_NUM_42, TUYA_IIC1_SCL);
    tkl_io_pinmux_config(TUYA_GPIO_NUM_43, TUYA_IIC1_SDA);
    if (tkl_i2c_init(TUYA_I2C_NUM_1, &cfg) != OPRT_OK) return false;
    uint8_t id;
    for (unsigned i = 0; i < 3; ++i) {
        sensor_write(0x68, 0xa5);
        tal_system_sleep(20);
        if (sensor_read(0x0f, &id, 1) && id == 0x11)
            return sensor_write(0x20, 0x47) && sensor_write(0x23, 0x88);
    }
    return false;
}

static void sleep_on_release(void)
{
    TUYA_GPIO_BASE_CFG_T input = {.direct = TUYA_GPIO_INPUT, .mode = TUYA_GPIO_FLOATING};
    if (tkl_gpio_init(BOARD_BUTTON_PIN, &input) != OPRT_OK) return;
    TUYA_WAKEUP_SOURCE_BASE_CFG_T wake = {0};
    wake.source = TUYA_WAKEUP_SOURCE_GPIO;
    wake.wakeup_para.gpio_param.gpio_num = BOARD_BUTTON_PIN;
    wake.wakeup_para.gpio_param.level = TUYA_GPIO_WAKEUP_RISE;
    if (tkl_wakeup_source_set(&wake) == OPRT_OK) {
        tkl_gpio_write(BOARD_BATTERY_ENABLE_PIN, TUYA_GPIO_LEVEL_LOW);
        tkl_cpu_sleep_mode_set(1, TUYA_CPU_DEEP_SLEEP);
        tkl_gpio_write(BOARD_BATTERY_ENABLE_PIN, TUYA_GPIO_LEVEL_HIGH);
    }
    input.mode = TUYA_GPIO_PULLUP;
    tkl_gpio_init(BOARD_BUTTON_PIN, &input);
    PR_ERR("A100 deep sleep failed");
}

static void controls(void *arg)
{
    key_t100 power = {.held = true, .down = true, .raw = true};
    key_t100 talk = power;
    shake_t100 motion = {0};
    chat_idle_timer_t idle = {0};
    bool armed = false;
    bool sensor = sensor_init(), chat = false, shaking = false, shutdown = false;
    uint32_t started = 0;
    if (!sensor) PR_WARN("SC7A20H unavailable");
    for (;;) {
        tal_system_sleep(20);
        uint32_t now = tal_system_get_millisecond();
        TUYA_GPIO_LEVEL_E p, t;
        if (tkl_gpio_read(BOARD_BUTTON_PIN, &p) != OPRT_OK ||
            tkl_gpio_read(BOARD_BUTTON2_PIN, &t) != OPRT_OK) continue;
        if (!keys_armed(a100_controls_enabled(), p == BOARD_POWER_KEY_ACTIVE_LV,
                        t == BOARD_AI_KEY_ACTIVE_LV, &armed)) {
            power = talk = (key_t100){0};
            motion = (shake_t100){0};
            if (chat) ai_user_event_notify(AI_USER_EVT_EXIT, NULL);
            if (chat || shaking) ai_audio_player_stop(AI_AUDIO_PLAYER_ALL);
            chat = shaking = shutdown = false;
            continue;
        }
        int pe = key_step(&power, p == BOARD_POWER_KEY_ACTIVE_LV, now, 2000);
        int te = key_step(&talk, t == BOARD_AI_KEY_ACTIVE_LV, now, 3000);
        if (shutdown) {
            if (!power.down) {
                sleep_on_release();
                tdl_disp_set_brightness(tdl_disp_find_dev(DISPLAY_NAME), DISPLAY_DEFAULT_BRIGHTNESS);
                shutdown = false;
            }
            continue;
        }
        // The same task owns page navigation and shake suppression. Never leave
        // the local chat flag set after the voice session has timed out.
        bool waiting = chat && !a100_voice_sending() && !a100_voice_accept_reply() &&
                       !ai_audio_player_is_playing();
        bool timeout = chat_idle_expired(&idle, waiting, now) && te == NO_KEY;
        if (pe || te == LONG_KEY || timeout) {
            if (timeout && !pe) PR_NOTICE("A100 chat idle 30s, returning home");
            if (chat) ai_user_event_notify(AI_USER_EVT_EXIT, NULL);
            ai_audio_player_stop(AI_AUDIO_PLAYER_ALL);
            chat = shaking = false;
            a100_page_set(0);
            if (pe == LONG_KEY) {
                shutdown = true;
                tdl_disp_set_brightness(tdl_disp_find_dev(DISPLAY_NAME), 0);
            } else if (!pe && te == LONG_KEY) {
                a100_setup_reset();
                guided_wechat_reprovision_mark();
                tuya_iot_client_t *client = tuya_iot_client_get();
                if (client && tuya_iot_activated(client)) tuya_iot_reset(client);
                else {
                    netmgr_conn_set(NETCONN_WIFI, NETCONN_CMD_RESET, NULL);
                    tal_system_reset();
                }
            }
            continue;
        }
        if (te == SHORT_KEY && !power.down) {
            if (shaking) ai_audio_player_stop(AI_AUDIO_PLAYER_ALL);
            shaking = false;
            idle = (chat_idle_timer_t){.waiting = true, .since = now};
            chat = true;
            motion = (shake_t100){0};
            a100_page_set(1);
            if (tuya_iot_is_connected()) ai_mode_handle_key(TDL_BUTTON_PRESS_SINGLE_CLICK, NULL);
        }
        if (chat || !sensor) continue;
        if (shaking && shake_expired(now, started)) {
            shaking = false;
            a100_page_set(0);
        }
        uint8_t data[6];
        if (!sensor_read(0xa8, data, sizeof(data))) {
            motion = (shake_t100){0};
            continue;
        }
        int mag = 0;
        for (int i = 0; i < 6; i += 2) {
            int v = (int16_t)(data[i] | data[i+1] << 8) >> 6;
            mag += v*v;
        }
        if (!power.down && shake_step(&motion, mag, now)) {
            started = now;
            shaking = true;
            a100_page_set(2);
            ai_audio_player_stop(AI_AUDIO_PLAYER_ALL);
            ai_audio_play_data(AI_AUDIO_CODEC_WAV, (uint8_t *)shake_sound, sizeof(shake_sound));
        }
    }
}

OPERATE_RET a100_controls_init(void)
{
    TUYA_GPIO_BASE_CFG_T input = {.direct = TUYA_GPIO_INPUT, .mode = TUYA_GPIO_PULLUP};
    OPERATE_RET rt;
    TUYA_CALL_ERR_RETURN(tkl_gpio_init(BOARD_BUTTON_PIN, &input));
    TUYA_CALL_ERR_RETURN(tkl_gpio_init(BOARD_BUTTON2_PIN, &input));
    THREAD_CFG_T cfg = {.priority = THREAD_PRIO_5, .stackDepth = 6144, .thrdname = "a100_keys"};
    return tal_thread_create_and_start(&worker, NULL, NULL, controls, NULL, &cfg);
}
#endif
