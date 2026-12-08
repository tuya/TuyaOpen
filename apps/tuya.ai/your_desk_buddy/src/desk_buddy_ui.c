#include "tal_api.h"
#include "desk_buddy_ui.h"
#include "desk_buddy_chat.h"
#include "app_ui_action.h"
#include "ai_manage_mode.h"

#include <stdatomic.h>
#include <stdio.h>

#include "board_com_api.h"
#include "desk_buddy_motion.h"
#include "tdl_encoder_manage.h"
#include "tdl_power_manage.h"
#include "lv_port_disp.h"
#include "lv_vendor.h"
#include "tuya_iot.h"
#include "tuya_ai_agent.h"
#include "ui_app.h"
#include "components/ui_status_bar.h"
#include "pages/ui_conversation.h"
#include "pages/ui_home.h"
#include "pages/ui_level_page.h"
#include "pages/ui_net_config.h"
#include "pages/ui_network.h"
#include "pages/ui_ota_page.h"
#ifdef ENABLE_DESK_BUDDY_CAMERA
#include "desk_buddy_camera.h"
#include "tdl_led_manage.h"
#include "pages/ui_takephoto.h"
#include "pages/ui_album.h"
#endif

extern OPERATE_RET ai_audio_volume_upload(void);

static atomic_bool online;
static atomic_bool unbind_requested;
static atomic_bool display_ready;
static atomic_bool pairing_requested;
static atomic_int conversation = UI_CONVERSATION_STANDBY;
static atomic_int display_volume = -1;
static atomic_int requested_volume = -1;
static QUEUE_HANDLE voice_queue;
static QUEUE_HANDLE encoder_queue;
static TDL_POWER_HANDLE power;
static TDL_ENCODER_HANDLE encoder;
static atomic_bool listening_ready;
static bool recording;
static bool touch_recording;
#ifdef ENABLE_DESK_BUDDY_CAMERA
static TDL_LED_HANDLE_T flash_led;
static TDL_LED_HANDLE_T flash_led_2;
static unsigned flash_connector = 4U;
static bool flash_active;
#endif

enum { VOICE_NONE, VOICE_START, VOICE_RELEASE, VOICE_CANCEL };
enum { NAV_HOLD_MS = 3000, TALK_HOLD_MS = 400 };
#define DESK_BUDDY_DISPLAY_BRIGHTNESS 100U
#define DESK_BUDDY_DISPLAY_MIN_BRIGHTNESS 5U
static THREAD_HANDLE worker;
#ifdef ENABLE_MOTION_SC7A20
static SEM_HANDLE motion_event;
#endif

#ifdef ENABLE_DESK_BUDDY_CAMERA
static void flash_set(bool on)
{
    if (!on && !flash_active) {
        return;
    }

    TDL_LED_HANDLE_T active = flash_connector == 4U ? flash_led : flash_led_2;
    TDL_LED_HANDLE_T inactive = flash_connector == 4U ? flash_led_2 : flash_led;
    if (inactive != NULL) (void)tdl_led_set_status(inactive, TDL_LED_OFF);
    if (active != NULL) (void)tdl_led_set_status(active, on ? TDL_LED_ON : TDL_LED_OFF);
    flash_active = on;
}

static TDL_LED_HANDLE_T open_flash_led(char *name)
{
    TDL_LED_HANDLE_T led = tdl_led_find_dev(name);
    OPERATE_RET rt = OPRT_OK;

    if (led == NULL || tdl_led_open(led) != OPRT_OK) {
        return NULL;
    }
    TUYA_CALL_ERR_LOG(tdl_led_set_status(led, TDL_LED_OFF));
    return led;
}
#endif

static bool encoder_button_pressed(void)
{
    uint8_t pressed = 0U;
    return encoder != NULL &&
           tdl_encoder_read_button(encoder, &pressed) == OPRT_OK &&
           pressed != 0U;
}

static void release_encoder(void)
{
    if (!encoder_button_pressed()) return;
    for (lv_indev_t *device = lv_indev_get_next(NULL); device != NULL; device = lv_indev_get_next(device)) {
        if (lv_indev_get_type(device) == LV_INDEV_TYPE_ENCODER) {
            lv_indev_reset(device, NULL);
            lv_indev_wait_release(device);
        }
    }
}

static void encoder_event_cb(TDL_ENCODER_HANDLE handle,
                             const TDL_ENCODER_EVENT_T *event,
                             void *user_data)
{
    (void)handle;
    (void)user_data;

    if (encoder_queue == NULL || event == NULL) return;
    switch (event->type) {
    case TDL_ENCODER_EVENT_BUTTON_DOWN:
    case TDL_ENCODER_EVENT_BUTTON_UP:
    case TDL_ENCODER_EVENT_BUTTON_SINGLE_CLICK:
    case TDL_ENCODER_EVENT_BUTTON_MULTI_CLICK:
    case TDL_ENCODER_EVENT_BUTTON_LONG_START:
    case TDL_ENCODER_EVENT_BUTTON_LONG_HOLD:
        {
            TDL_ENCODER_EVENT_T copy = *event;
            (void)tal_queue_post(encoder_queue, &copy, 0);
        }
        break;
    default:
        break;
    }
}

static int ota_start_event_cb(void *data)
{
    tuya_ota_event_data_t *event = (tuya_ota_event_data_t *)data;
    if (event == NULL || event->msg == NULL) return OPRT_INVALID_PARM;
    desk_buddy_ui_ota_started(event->msg->sw_ver[0] != '\0' ? event->msg->sw_ver : NULL);
    return OPRT_OK;
}

static int ota_process_event_cb(void *data)
{
    tuya_ota_event_data_t *event = (tuya_ota_event_data_t *)data;
    if (event == NULL) return OPRT_INVALID_PARM;
    desk_buddy_ui_ota_progress(event->progress);
    return OPRT_OK;
}

static int ota_finished_event_cb(void *data)
{
    (void)data;
    desk_buddy_ui_ota_finished();
    return OPRT_OK;
}

static int ota_failed_event_cb(void *data)
{
    (void)data;
    desk_buddy_ui_ota_failed();
    return OPRT_OK;
}

static void request_ota_check(void)
{
    OPERATE_RET rt = tuya_iot_reset_upgrade_detect_timer(1000);
    if (rt != OPRT_OK) {
        PR_WARN("[OTA] silent upgrade detection unavailable: %d", rt);
    }
}

static void level_changed(UI_LEVEL_KIND_T kind, uint8_t value)
{
    if (kind == UI_LEVEL_VOLUME) {
        atomic_store(&requested_volume, value);
    } else if (kind == UI_LEVEL_BRIGHTNESS) {
        uint8_t output = value < DESK_BUDDY_DISPLAY_MIN_BRIGHTNESS ?
                         DESK_BUDDY_DISPLAY_MIN_BRIGHTNESS : value;
        disp_set_backlight(lv_display_get_default(), output);
    }
}

static void request_unbind(void)
{
    atomic_store(&unbind_requested, true);
}

static bool set_recording(bool pressed, bool touch)
{
    if (pressed) {
        if (recording || !atomic_load(&online) || !ui_conversation_can_record()) return false;
        int action = VOICE_START;
        if (tal_queue_post(voice_queue, &action, 0) != OPRT_OK) return false;
        recording = true;
        touch_recording = touch;
        atomic_store(&conversation, UI_CONVERSATION_LISTEN);
        ui_conversation_set_state(UI_CONVERSATION_LISTEN);
    } else if (recording && touch_recording == touch) {
        int action = VOICE_RELEASE;
        if (tal_queue_post(voice_queue, &action, 0) != OPRT_OK) return false;
        recording = false;
        atomic_store(&conversation, UI_CONVERSATION_IDENTIFY);
        ui_conversation_set_state(UI_CONVERSATION_IDENTIFY);
    }
    return true;
}

static bool touch_record(bool pressed)
{
    return set_recording(pressed, true);
}

static void cancel_voice(void)
{
    recording = false;
    int action = VOICE_CANCEL;
    OPERATE_RET rt = tal_queue_post(voice_queue, &action, 0);
    if (rt != OPRT_OK) PR_WARN("Could not queue voice cancel: %d", rt);
}

static void poll_voice(uint32_t now_ms)
{
    static uint32_t started_at;
    static int action;

    if (action == VOICE_NONE && tal_queue_fetch(voice_queue, &action, 0) != OPRT_OK) return;
    if (action == VOICE_START) {
        atomic_store(&listening_ready, false);
        started_at = now_ms;
        if (ai_mode_get_state() == AI_MODE_STATE_SPEAK) {
            (void)ai_mode_handle_key(TDL_BUTTON_PRESS_SINGLE_CLICK, NULL);
        }
        (void)ai_mode_handle_key(TDL_BUTTON_LONG_PRESS_START, NULL);
    } else if (action == VOICE_RELEASE) {
        if (!atomic_load(&listening_ready) && now_ms - started_at < 1000U) return;
        if (ai_mode_get_state() == AI_MODE_STATE_LISTEN) {
            (void)ai_mode_handle_key(TDL_BUTTON_PRESS_UP, NULL);
        } else {
            int expected = UI_CONVERSATION_IDENTIFY;
            atomic_compare_exchange_strong(&conversation, &expected, UI_CONVERSATION_NOT_HEARD);
        }
    } else if (action == VOICE_CANCEL) {
        (void)ai_mode_handle_key(TDL_BUTTON_PRESS_SINGLE_CLICK, NULL);
    }
    action = VOICE_NONE;
}

static void log_encoder_event(UI_APP_PAGE_T page, const char *event, uint32_t held_ms)
{
    static const char *const names[UI_APP_PAGE_COUNT] = {
        [UI_APP_HOME] = "home", [UI_APP_SETTINGS] = "settings",
        [UI_APP_TAKEPHOTO] = "vision", [UI_APP_GAME] = "2048",
        [UI_APP_VOLUME] = "volume", [UI_APP_BRIGHTNESS] = "brightness",
        [UI_APP_NET] = "network", [UI_APP_OTA] = "ota",
        [UI_APP_NET_CONFIG] = "provisioning", [UI_APP_CONVERSATION] = "conversation",
        [UI_APP_ALBUM] = "album",
    };
    PR_NOTICE("[ENCODER] event=%s page=%s held_ms=%u", event, names[page], (unsigned)held_ms);
}

static void handle_encoder(lv_timer_t *timer)
{
    (void)timer;
    static UI_APP_PAGE_T pressed_page;
    static uint32_t pressed_at;
    static bool down, handled, ignore_clicks;
    if (!ui_app_is_ready()) return;

    TDL_ENCODER_EVENT_T event;
    while (tal_queue_fetch(encoder_queue, &event, 0) == OPRT_OK) {
        UI_APP_PAGE_T page = ui_app_get_page();
        switch (event.type) {
        case TDL_ENCODER_EVENT_BUTTON_DOWN:
            pressed_page = page;
            pressed_at = lv_tick_get();
            down = true;
            handled = page == UI_APP_HOME && ui_home_activity();
            ignore_clicks = handled;
            if (handled) log_encoder_event(page, "wake_gif", 0);
            break;
        case TDL_ENCODER_EVENT_BUTTON_UP:
            down = false;
            if (recording && !touch_recording && page == UI_APP_CONVERSATION) set_recording(false, false);
            if (!handled && page == pressed_page && page != UI_APP_HOME) {
                log_encoder_event(page, "single_click", lv_tick_elaps(pressed_at));
                if (page == UI_APP_CONVERSATION) {
                    cancel_voice();
                    atomic_store(&conversation, UI_CONVERSATION_TIMEOUT);
                    ui_conversation_set_state(UI_CONVERSATION_TIMEOUT);
                }
            }
            break;
        case TDL_ENCODER_EVENT_BUTTON_LONG_START:
            /* A long press cannot produce a click event. */
            ignore_clicks = false;
            break;
        case TDL_ENCODER_EVENT_BUTTON_SINGLE_CLICK:
            if (ignore_clicks) {
                ignore_clicks = false;
                break;
            }
            if (page == UI_APP_HOME) {
                log_encoder_event(page, "single_click", 0);
                atomic_store(&conversation, UI_CONVERSATION_STANDBY);
                ui_conversation_start();
            }
            break;
        case TDL_ENCODER_EVENT_BUTTON_MULTI_CLICK:
            if (ignore_clicks) {
                ignore_clicks = false;
                break;
            }
            if (page == UI_APP_HOME && event.click_count >= 2U) {
                log_encoder_event(page, event.click_count == 2U ? "double_click" : "triple_click", 0);
                ui_app_show_page(event.click_count == 2U ? UI_APP_TAKEPHOTO : UI_APP_GAME);
            }
            break;
        default:
            break;
        }
    }

    if (!down || handled || ui_app_get_page() != pressed_page) return;

    UI_APP_PAGE_T page = ui_app_get_page();
    if (page == UI_APP_CONVERSATION && lv_tick_elaps(pressed_at) >= TALK_HOLD_MS) {
        log_encoder_event(page, "hold_to_talk", lv_tick_elaps(pressed_at));
        set_recording(true, false);
        handled = true;
        ignore_clicks = true;
    } else if (lv_tick_elaps(pressed_at) >= NAV_HOLD_MS) {
        log_encoder_event(page, "long_press_3s", lv_tick_elaps(pressed_at));
        if (page == UI_APP_HOME) ui_app_show_settings();
        if (page == UI_APP_VOLUME || page == UI_APP_BRIGHTNESS || page == UI_APP_NET ||
            page == UI_APP_OTA) ui_app_show_settings();
        if (page == UI_APP_TAKEPHOTO) ui_app_show_page(ui_app_photo_return_page());
        if (page == UI_APP_ALBUM) ui_app_show_page(UI_APP_TAKEPHOTO);
        if (page == UI_APP_GAME || page == UI_APP_SETTINGS) ui_app_show_home();
        handled = true;
        ignore_clicks = true;
    }
}

static void refresh_ui(lv_timer_t *timer)
{
    (void)timer;
    if (!ui_app_is_ready()) return;

    uint32_t millivolts = 0U;
    TDL_CHG_STATE_E charge_state = TDL_CHG_DISCHARGE;
    if (power != NULL) {
        (void)tdl_power_battery_get_voltage(power, &millivolts);
        (void)tdl_power_charger_get_state(power, &charge_state);
    }
    bool charging = charge_state == TDL_CHG_CHARGING || charge_state == TDL_CHG_FULL;
    ui_status_bar_set_battery_charging(charging);
    if (millivolts != 0U) {
        ui_status_bar_set_battery_level(millivolts >= 4200U ? UI_STATUS_BATTERY_FULL :
                                        millivolts >= 3750U ? UI_STATUS_BATTERY_HALF :
                                        millivolts > 3500U ? UI_STATUS_BATTERY_QUARTER :
                                                           UI_STATUS_BATTERY_LOW);
    }
    bool connected = atomic_load(&online);
    ui_status_bar_set_wifi_connected(connected);
    static int last_minute = -1;
    POSIX_TM_S now;
    bool time_valid = tal_time_get_posix() != 0U &&
                      tal_time_get_local_time_custom(0, &now) == OPRT_OK;
    if (time_valid) {
        int minute = (((now.tm_year * 12 + now.tm_mon) * 31 + now.tm_mday) * 24 +
                      now.tm_hour) * 60 + now.tm_min;
        if (minute != last_minute) {
            last_minute = minute;
            ui_status_bar_set_time(now.tm_hour, now.tm_min);
            ui_home_set_datetime(now.tm_hour, now.tm_min, now.tm_year + 1900,
                                 now.tm_mon + 1, now.tm_mday, now.tm_wday);
        }
    }
#ifdef ENABLE_MOTION_SC7A20
    static const char *last_motion;
    const char *motion = desk_buddy_motion_label();
    if (motion != last_motion) {
        last_motion = motion;
        if (ui_app_get_page() == UI_APP_HOME) ui_home_set_motion(motion);
    }
#endif

    int volume = atomic_exchange(&display_volume, -1);
    if (volume >= 0) ui_level_page_set_value(UI_LEVEL_VOLUME, volume);

    UI_APP_PAGE_T page = ui_app_get_page();
    bool pairing_started = atomic_exchange(&pairing_requested, false);
    if (pairing_started) ui_net_config_start();
    if ((pairing_started || page == UI_APP_NET_CONFIG) && connected) {
        ui_net_config_connected();
    }

    if (page == UI_APP_HOME) ui_home_tick();
    if (page == UI_APP_CONVERSATION) {
        ui_conversation_set_state(atomic_load(&conversation));
    } else if (recording) {
        cancel_voice();
    }

}

static void poll_peripherals(void *arg)
{
    OPERATE_RET rt;
    (void)arg;
#ifdef ENABLE_MOTION_SC7A20
    bool motion_ready = false;
#endif
    for (;;) {
        uint32_t now_ms = (uint32_t)tal_system_get_millisecond();
#ifdef ENABLE_MOTION_SC7A20
        desk_buddy_motion_process(now_ms, motion_ready, motion_event);
#endif
#ifdef ENABLE_DESK_BUDDY_CAMERA
        desk_buddy_camera_poll();
        ui_takephoto_poll();
        ui_album_poll();
#endif
        poll_voice(now_ms);
        int volume = atomic_exchange(&requested_volume, -1);
        if (volume >= 0 && desk_buddy_chat_set_volume(volume) == OPRT_OK && atomic_load(&online)) {
            TUYA_CALL_ERR_LOG(ai_audio_volume_upload());
        }
        if (atomic_exchange(&unbind_requested, false)) {
            TUYA_CALL_ERR_LOG(tuya_iot_reset(tuya_iot_client_get()));
        }
#ifdef ENABLE_MOTION_SC7A20
        motion_ready = tal_semaphore_wait(motion_event, 10U) == OPRT_OK;
#else
        tal_system_sleep(10U);
#endif
    }
}

OPERATE_RET desk_buddy_ui_power_start(void)
{
    return OPRT_OK;
}

OPERATE_RET desk_buddy_ui_init(const char *product_id, const char *uuid)
{
    OPERATE_RET rt;
    lv_vendor_init(DISPLAY_NAME);
    encoder = tdl_encoder_find_dev(ENCODER_NAME);
    power = tdl_power_find(POWER_NAME);
    lv_display_t *display = lv_display_get_default();
    if (display == NULL) return OPRT_COM_ERROR;
    TUYA_CALL_ERR_RETURN(tal_queue_create_init(&voice_queue, sizeof(int), 8));
    TUYA_CALL_ERR_RETURN(tal_queue_create_init(&encoder_queue, sizeof(TDL_ENCODER_EVENT_T), 16));
    if (encoder == NULL) return OPRT_COM_ERROR;
    TUYA_CALL_ERR_RETURN(tdl_encoder_set_callback(encoder, encoder_event_cb, NULL));

    lv_vendor_disp_lock();
    lv_obj_t *screen = lv_screen_active();
    if (screen != NULL) {
        lv_obj_set_style_bg_color(screen, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
        lv_obj_invalidate(screen);
        lv_refr_now(display);
    }
    lv_vendor_disp_unlock();
    disp_set_backlight(display, DESK_BUDDY_DISPLAY_BRIGHTNESS);
    lv_vendor_disp_lock();
    ui_level_page_set_value(UI_LEVEL_BRIGHTNESS, DESK_BUDDY_DISPLAY_BRIGHTNESS);
    ui_level_page_set_changed_cb(level_changed);
    ui_conversation_set_hold_cb(touch_record);
    ui_network_set_unbind_cb(request_unbind);
    ui_ota_page_set_check_cb(request_ota_check);
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_OTA_START_NOTIFY, "desk_buddy_ota",
                                             ota_start_event_cb, SUBSCRIBE_TYPE_NORMAL));
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_OTA_PROCESS_NOTIFY, "desk_buddy_ota",
                                             ota_process_event_cb, SUBSCRIBE_TYPE_NORMAL));
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_OTA_FINISHED_NOTIFY, "desk_buddy_ota",
                                             ota_finished_event_cb, SUBSCRIBE_TYPE_NORMAL));
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_OTA_FAILED_NOTIFY, "desk_buddy_ota",
                                             ota_failed_event_cb, SUBSCRIBE_TYPE_NORMAL));
    char url[192];
    int length = snprintf(url, sizeof(url), "https://smartapp.tuya.com/s/p?p=%s&uuid=%s&v=2.0",
                          product_id, uuid);
    if (length > 0 && (size_t)length < sizeof(url)) ui_net_config_set_url(url);
    release_encoder();
#ifdef ENABLE_DESK_BUDDY_CAMERA
    flash_led = open_flash_led(BOARD_FLASH_LED_NAME);
    flash_led_2 = open_flash_led(BOARD_FLASH_LED_NAME_2);
    flash_connector = 4U;
    flash_set(false);
    ui_takephoto_set_flash_output(flash_set);
    TUYA_CALL_ERR_LOG(desk_buddy_camera_init());
#endif
    app_ui_action_register();
    lv_timer_t *status_timer = lv_timer_create(refresh_ui, 250U, NULL);
    lv_timer_t *encoder_timer = lv_timer_create(handle_encoder, 20U, NULL);
    if (status_timer != NULL && encoder_timer != NULL) ui_app_start();
    else {
        if (status_timer != NULL) lv_timer_delete(status_timer);
        if (encoder_timer != NULL) lv_timer_delete(encoder_timer);
    }
    lv_vendor_disp_unlock();
    if (status_timer == NULL || encoder_timer == NULL) return OPRT_MALLOC_FAILED;

    THREAD_CFG_T config = {.stackDepth = 4096U, .priority = THREAD_PRIO_2, .thrdname = "watch_io"};
#ifdef ENABLE_MOTION_SC7A20
    TUYA_CALL_ERR_RETURN(tal_semaphore_create_init(&motion_event, 0U, 1U));
#endif
    rt = tal_thread_create_and_start(&worker, NULL, NULL, poll_peripherals, NULL, &config);
    if (rt != OPRT_OK) {
#ifdef ENABLE_MOTION_SC7A20
        tal_semaphore_release(motion_event);
#endif
        return rt;
    }
    lv_vendor_start(4, 8U * 1024U);
    atomic_store(&display_ready, true);
    return OPRT_OK;
}

void desk_buddy_ui_set_online(bool connected)
{
#ifdef ENABLE_DESK_BUDDY_CAMERA
    desk_buddy_camera_set_online(connected);
    ui_album_set_online(connected);
#endif
    atomic_store(&online, connected);
}

void desk_buddy_ui_pairing_token_received(void)
{
    atomic_store(&pairing_requested, true);
}

void desk_buddy_ui_sync_volume(void)
{
    atomic_store(&display_volume, desk_buddy_chat_get_volume());
}

void desk_buddy_ui_set_camera_connector(unsigned connector)
{
#ifdef ENABLE_DESK_BUDDY_CAMERA
    if (connector != 3U && connector != 4U) return;
    flash_connector = connector;
    flash_set(ui_takephoto_get_flash_mode() == UI_TAKEPHOTO_FLASH_ON);
#else
    (void)connector;
#endif
}

void desk_buddy_ui_ota_started(const char *version)
{
    if (!atomic_load(&display_ready)) return;
    ui_app_show_ota();
    lv_vendor_disp_lock();
    if (version != NULL) ui_ota_set_versions(NULL, version);
    ui_ota_set_progress(0U);
    lv_vendor_disp_unlock();
}

void desk_buddy_ui_ota_progress(uint8_t progress)
{
    if (!atomic_load(&display_ready)) return;
    lv_vendor_disp_lock();
    ui_ota_set_progress(progress);
    lv_vendor_disp_unlock();
}

void desk_buddy_ui_ota_finished(void)
{
    if (!atomic_load(&display_ready)) return;
    lv_vendor_disp_lock();
    ui_ota_set_progress(100U);
    lv_vendor_disp_unlock();
}

void desk_buddy_ui_ota_failed(void)
{
    if (!atomic_load(&display_ready)) return;
    lv_vendor_disp_lock();
    ui_ota_set_state(UI_OTA_FAILED);
    lv_vendor_disp_unlock();
}

void desk_buddy_ui_chat_event(const AI_NOTIFY_EVENT_T *event)
{
#ifdef ENABLE_DESK_BUDDY_CAMERA
    desk_buddy_camera_chat_event(event);
#endif
    if (ui_app_get_page() != UI_APP_CONVERSATION) return;
    UI_CONVERSATION_STATE_T state;
    if (atomic_load(&conversation) == UI_CONVERSATION_TIMEOUT) return;
    switch (event->type) {
    case AI_USER_EVT_MODE_STATE_UPDATE:
        switch ((AI_MODE_STATE_E)(uintptr_t)event->data) {
        case AI_MODE_STATE_LISTEN:
            atomic_store(&listening_ready, true);
            return;
        case AI_MODE_STATE_WAIT_ASR:
        case AI_MODE_STATE_UPLOAD: state = UI_CONVERSATION_IDENTIFY; break;
        case AI_MODE_STATE_THINK: state = UI_CONVERSATION_THINK; break;
        case AI_MODE_STATE_SPEAK: state = UI_CONVERSATION_SPEAK; break;
        case AI_MODE_STATE_IDLE: {
            int previous = atomic_load(&conversation);
            if (previous == UI_CONVERSATION_LISTEN ||
                previous == UI_CONVERSATION_IDENTIFY || previous == UI_CONVERSATION_THINK) {
                atomic_compare_exchange_strong(&conversation, &previous, UI_CONVERSATION_NOT_HEARD);
            }
            return;
        }
        default: return;
        }
        break;
    case AI_USER_EVT_ASR_EMPTY:
    case AI_USER_EVT_ASR_ERROR:
        state = UI_CONVERSATION_NOT_HEARD;
        break;
    case AI_USER_EVT_ASR_OK:
        state = UI_CONVERSATION_THINK;
        break;
    case AI_USER_EVT_VAD_TIMEOUT:
        state = UI_CONVERSATION_NOT_HEARD;
        break;
    case AI_USER_EVT_PLAY_END:
        if (atomic_load(&conversation) != UI_CONVERSATION_SPEAK) return;
        state = UI_CONVERSATION_STANDBY;
        break;
    default:
        return;
    }
    atomic_store(&conversation, state);
}
