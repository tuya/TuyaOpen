#include "tal_api.h"
#if defined(ENABLE_WIFI) && ENABLE_WIFI
#include "tkl_wifi.h"
#endif
#include "desk_buddy_ui.h"
#include "desk_buddy_chat.h"
#include "app_ui_action.h"
#include "ai_manage_mode.h"
#include "ai_audio_player.h"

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
#include "components/ui_hold_icon.h"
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
static atomic_uint ota_request;
static atomic_bool voice_cancel_pending;
static atomic_bool conversation_lost;
enum { BIND_INACTIVE, BIND_LISTENING, BIND_PAIRING, BIND_JOINING, BIND_FAILED, BIND_CONNECTED };
static atomic_int bind_phase;
static atomic_bool bind_changed;
static atomic_bool bind_open;
static atomic_int conversation = UI_CONVERSATION_STANDBY;
static atomic_int display_volume = -1;
static atomic_int requested_volume = -1;
static atomic_int requested_brightness = -1;
static atomic_int committed_volume = -1;
static QUEUE_HANDLE voice_queue;
static QUEUE_HANDLE encoder_queue;
static TDL_POWER_HANDLE power;
static TDL_ENCODER_HANDLE encoder;
static lv_obj_t *encoder_hold_mask;
static lv_obj_t *encoder_hold_icon;
static atomic_bool listening_ready;
static atomic_bool volume_notice_requested;
static atomic_bool volume_report_pending;
static atomic_bool charging_state;
static atomic_bool shutdown_requested;
static uint16_t low_battery_mv = 3300U;
static bool recording;
static bool touch_recording;
#ifdef ENABLE_DESK_BUDDY_CAMERA
static TDL_LED_HANDLE_T flash_led;
static TDL_LED_HANDLE_T flash_led_2;
static unsigned flash_connector = 4U;
static bool flash_active;
#endif

enum { VOICE_NONE, VOICE_START, VOICE_RELEASE };
enum {
    NAV_HOLD_MS = 3000,
    TALK_HOLD_MS = 400,
    POWER_HOLD_MS = 5000,
    POWER_OFF_HINT_MS = 600,
};
enum {
    VOLUME_VALUE_MASK = 0xFF,
    VOLUME_COMMIT_FLAG = 0x100,
    VOLUME_PREVIEW_INTERVAL_MS = 70,
    VOLUME_SAVE_DELAY_MS = 180,
    VOLUME_REPORT_RETRY_MS = 1000,
};
#define DESK_BUDDY_DISPLAY_BRIGHTNESS 100U
#define DESK_BUDDY_DISPLAY_MIN_BRIGHTNESS 5U
static THREAD_HANDLE worker;
static bool home_low_battery;
static uint8_t effective_brightness = DESK_BUDDY_DISPLAY_BRIGHTNESS;
enum { HOME_DIM_MS = 30000, HOME_DEEP_DIM_MS = 120000, IDLE_RETURN_MS = 180000 };

#ifdef ENABLE_LVGL_ENCODER
enum {
    ENCODER_SOUND_INTERVAL_MS = 150,
    ENCODER_SOUND_ENABLED = 0x80,
};
static const char encoder_sound_key[] = "watch_enc_sfx";
static atomic_uint encoder_sound_setting = UI_ENCODER_SOUND_RATCHET;
static uint8_t encoder_sound_saved = UI_ENCODER_SOUND_RATCHET;
#endif

#define EMBED_SOUND(name, path) \
    __asm__(".pushsection .rodata." #name ", \"a\"\n" \
            ".balign 4\n" \
            #name ":\n.incbin \"" path "\"\n" \
            #name "_end:\n.popsection\n"); \
    extern const uint8_t name[], name##_end[]

EMBED_SOUND(volume_notice_mp3, VOLUME_NOTICE_MP3_FILE);
#ifdef ENABLE_LVGL_ENCODER
EMBED_SOUND(encoder_bubblepop_mp3, ENCODER_BUBBLEPOP_MP3_FILE);
EMBED_SOUND(encoder_bead_mp3, ENCODER_BEAD_MP3_FILE);
EMBED_SOUND(encoder_ratchet_mp3, ENCODER_RATCHET_MP3_FILE);
EMBED_SOUND(encoder_cylinder_mp3, ENCODER_CYLINDER_MP3_FILE);
#endif
#undef EMBED_SOUND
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

#ifdef ENABLE_LVGL_ENCODER
static void load_encoder_sound(void)
{
    uint8_t *value = NULL;
    size_t size = 0;
    if (tal_kv_get(encoder_sound_key, &value, &size) != OPRT_OK) return;
    if (size == 1U && (value[0] & ~ENCODER_SOUND_ENABLED) < UI_ENCODER_SOUND_COUNT) {
        encoder_sound_saved = value[0];
        atomic_store(&encoder_sound_setting, encoder_sound_saved);
    }
    tal_kv_free(value);
}

static void encoder_sound_changed(bool enabled, UI_ENCODER_SOUND_T sound)
{
    atomic_store(&encoder_sound_setting, (unsigned)sound | (enabled ? ENCODER_SOUND_ENABLED : 0U));
}

static void save_encoder_sound(uint32_t now_ms)
{
    static uint32_t last_attempt;
    uint8_t setting = (uint8_t)atomic_load(&encoder_sound_setting);
    if (setting == encoder_sound_saved || now_ms - last_attempt < 1000U) return;
    last_attempt = now_ms;
    OPERATE_RET rt = tal_kv_set(encoder_sound_key, &setting, sizeof(setting));
    if (rt == OPRT_OK) encoder_sound_saved = setting;
    else PR_WARN("[ENCODER] Save sound setting failed: %d", rt);
}

static void encoder_turned(void)
{
    if (ui_app_get_page() == UI_APP_HOME) ui_home_activity();
}

static bool play_tone(unsigned sound)
{
    static const struct {
        const uint8_t *data;
        const uint8_t *end;
    } sounds[UI_ENCODER_SOUND_COUNT] = {
        [UI_ENCODER_SOUND_RATCHET] = {encoder_ratchet_mp3, encoder_ratchet_mp3_end},
        [UI_ENCODER_SOUND_CYLINDER] = {encoder_cylinder_mp3, encoder_cylinder_mp3_end},
        [UI_ENCODER_SOUND_BUBBLEPOP] = {encoder_bubblepop_mp3, encoder_bubblepop_mp3_end},
        [UI_ENCODER_SOUND_BEAD] = {encoder_bead_mp3, encoder_bead_mp3_end},
    };
    static uint32_t last_played_at;

    if (sound >= UI_ENCODER_SOUND_COUNT || desk_buddy_chat_get_volume() <= 0) return false;
    if (ai_audio_player_is_playing()) return false;

    uint32_t now = (uint32_t)tal_system_get_millisecond() | 1U;
    if (last_played_at != 0U && now - last_played_at < ENCODER_SOUND_INTERVAL_MS) return false;
    last_played_at = now;

    uint32_t size = (uintptr_t)sounds[sound].end - (uintptr_t)sounds[sound].data;
    OPERATE_RET rt = ai_audio_play_data(AI_AUDIO_CODEC_MP3, (uint8_t *)sounds[sound].data, size);
    if (rt != OPRT_OK) PR_WARN("[ENCODER] Play sound failed: %d", rt);
    return true;
}

static void play_encoder_sound(void)
{
    UI_APP_PAGE_T page = ui_app_get_page();
    if (page != UI_APP_SETTINGS && page != UI_APP_VOLUME && page != UI_APP_ENCODER_SOUND) return;
    unsigned setting = atomic_load(&encoder_sound_setting);
    if (setting & ENCODER_SOUND_ENABLED) play_tone(setting & ~ENCODER_SOUND_ENABLED);
}

static void poll_tone_preview(void)
{
    static UI_ENCODER_SOUND_T pending = UI_ENCODER_SOUND_COUNT;
    static uint32_t requested_at;
    if (ui_app_get_page() != UI_APP_ENCODER_TONE) {
        pending = UI_ENCODER_SOUND_COUNT;
        return;
    }
    UI_ENCODER_SOUND_T sound = ui_level_page_take_preview();
    if (sound != UI_ENCODER_SOUND_COUNT) {
        pending = sound;
        requested_at = lv_tick_get();
    }
    /* Keep only the latest detent while the previous short sample finishes. */
    if (pending != UI_ENCODER_SOUND_COUNT &&
        (lv_tick_elaps(requested_at) > 350U || play_tone(pending))) {
        pending = UI_ENCODER_SOUND_COUNT;
    }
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
#ifdef ENABLE_LVGL_ENCODER
    case TDL_ENCODER_EVENT_ROTATE:
#endif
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

static bool main_ota_event(const tuya_ota_event_data_t *event)
{
    return event != NULL && event->msg != NULL && event->msg->channel == 0U;
}

static int ota_start_event_cb(void *data)
{
    const tuya_ota_event_data_t *event = data;
    if (main_ota_event(event)) desk_buddy_ui_ota_started(event->msg->sw_ver);
    return OPRT_OK;
}

static int ota_process_event_cb(void *data)
{
    const tuya_ota_event_data_t *event = data;
    if (main_ota_event(event)) desk_buddy_ui_ota_progress(event->progress);
    return OPRT_OK;
}

static int ota_finished_event_cb(void *data)
{
    if (main_ota_event(data)) desk_buddy_ui_ota_finished();
    return OPRT_OK;
}

static int ota_failed_event_cb(void *data)
{
    if (main_ota_event(data)) desk_buddy_ui_ota_failed();
    return OPRT_OK;
}

static void request_ota_check(uint32_t request)
{
    atomic_store(&ota_request, request);
    if (request != 0U && !atomic_load(&online)) ui_ota_check_disconnected();
}

static const char *main_version(const cJSON *info)
{
    const cJSON *channel = cJSON_GetObjectItem(info, "type");
    const cJSON *version = cJSON_GetObjectItem(info, "version");
    if (!cJSON_IsNumber(channel) || channel->valuedouble != 0 || !cJSON_IsString(version)) return NULL;
    return version->valuestring;
}

static void ota_check_response(atop_base_response_t *response, void *context)
{
    UI_OTA_STATE_T result = UI_OTA_CHECK_FAILED;
    const char *version = NULL;
    if (response != NULL && response->success) {
        /* Missing data is inconclusive. Only an explicit JSON null means no update. */
        if (cJSON_IsNull(response->result)) result = UI_OTA_IDLE;
        else if (cJSON_IsObject(response->result)) {
            version = main_version(response->result);
            if (version != NULL) result = UI_OTA_AVAILABLE;
        }
    }
    lv_vendor_disp_lock();
    if (!atomic_load(&online)) result = UI_OTA_CHECK_FAILED;
    ui_ota_check_complete((uint32_t)(uintptr_t)context, result, version);
    lv_vendor_disp_unlock();
}

/* Run on the IoT loop so the display task never touches the MATOP message list. */
void desk_buddy_ui_poll_ota(void)
{
    uint32_t request = atomic_exchange(&ota_request, 0U);
    if (request == 0U) return;
    void *context = (void *)(uintptr_t)request;
    tuya_iot_client_t *client = tuya_iot_client_get();
    if (!atomic_load(&online) || client == NULL ||
        matop_service_upgrade_info_get(&client->matop, 0, ota_check_response, context) != OPRT_OK) {
        ota_check_response(NULL, context);
    }
}

void desk_buddy_ui_ota_available(const cJSON *info)
{
    const char *version = main_version(info);
    if (!atomic_load(&display_ready) || version == NULL) return;
    lv_vendor_disp_lock();
    if (ui_app_get_page() == UI_APP_OTA && !ui_ota_is_updating() && ui_ota_set_versions(NULL, version)) {
        ui_ota_set_state(UI_OTA_AVAILABLE);
    }
    lv_vendor_disp_unlock();
}

#if defined(ENABLE_WIFI) && ENABLE_WIFI
static THREAD_HANDLE wifi_power_thread;
static SEM_HANDLE wifi_power_event;
static atomic_int wifi_interval;
static atomic_bool wifi_soft_off;
static atomic_bool wifi_unavailable;

static void request_wifi_power(int interval)
{
    if (wifi_power_event && !atomic_load(&wifi_unavailable) && atomic_exchange(&wifi_interval, interval) != interval) {
        (void)tal_semaphore_post(wifi_power_event);
    }
}

/* Keep blocking driver calls out of LVGL, peripheral polling and MQTT. */
static void wifi_power_task(void *arg)
{
    (void)arg;
    uint32_t wait = SEM_WAIT_FOREVER;
    for (;;) {
        (void)tal_semaphore_wait(wifi_power_event, wait);
        int interval = atomic_load(&wifi_interval);
        OPERATE_RET ret = tkl_wifi_set_lp_mode(interval != 0, (uint8_t)interval);
        wait = SEM_WAIT_FOREVER;
        if (ret == OPRT_NOT_SUPPORTED) {
            PR_NOTICE("[POWER] Dynamic Wi-Fi power saving unavailable");
            atomic_store(&wifi_unavailable, true);
            tal_thread_delete(wifi_power_thread);
            return;
        }
        if (ret != OPRT_OK) {
            PR_WARN("[POWER] Wi-Fi interval=%d status=%d", interval, ret);
            wait = 30000U;
        }
    }
}

static void start_wifi_power_task(void)
{
    THREAD_CFG_T cfg = {.stackDepth = 4096U, .priority = THREAD_PRIO_2, .thrdname = "wifi_power"};
    if (tal_semaphore_create_init(&wifi_power_event, 0U, 1U) != OPRT_OK ||
        tal_thread_create_and_start(&wifi_power_thread, NULL, NULL, wifi_power_task, NULL, &cfg) != OPRT_OK) {
        if (wifi_power_event) tal_semaphore_release(wifi_power_event);
        wifi_power_event = NULL;
        PR_WARN("[POWER] Wi-Fi power task unavailable");
    }
}

static void update_wifi_power(void)
{
    uint32_t idle = lv_display_get_inactive_time(lv_display_get_default());
    bool quiet = idle >= HOME_DIM_MS && atomic_load(&online) && ui_app_get_page() == UI_APP_HOME &&
                 !recording && !atomic_load(&unbind_requested) && !ui_ota_is_updating() &&
                 !ai_audio_player_is_playing();
    request_wifi_power(quiet ? (idle >= HOME_DEEP_DIM_MS ? 3 : 1) : 0);
}
#endif

static uint8_t brightness_target(uint8_t manual, uint32_t idle_ms, bool low_battery)
{
    unsigned percent = 100U;
    if (idle_ms >= HOME_DIM_MS) {
        percent = low_battery ? 20U : (idle_ms >= HOME_DEEP_DIM_MS ? 30U : 60U);
    }
    unsigned duty = (manual * percent + 50U) / 100U;
    return duty < DESK_BUDDY_DISPLAY_MIN_BRIGHTNESS ? DESK_BUDDY_DISPLAY_MIN_BRIGHTNESS : (uint8_t)duty;
}

/* The 20 ms input timer adjusts the output only. The slider retains the user's setting. */
static void update_backlight(void)
{
    uint32_t idle = ui_app_get_page() == UI_APP_HOME ? lv_display_get_inactive_time(lv_display_get_default()) : 0U;
    uint8_t target = brightness_target(ui_level_page_get_value(UI_LEVEL_BRIGHTNESS), idle, home_low_battery);
    if (target == effective_brightness) return;
    int delta = (int)target - effective_brightness;
    effective_brightness += delta > 5 ? 5 : (delta < -2 ? -2 : delta);
    atomic_store(&requested_brightness, effective_brightness);
}

static void level_changed(UI_LEVEL_KIND_T kind, uint8_t value, bool commit)
{
    if (kind == UI_LEVEL_VOLUME) {
        atomic_store(&requested_volume, (int)value | (commit ? VOLUME_COMMIT_FLAG : 0));
        if (commit && value > 0U) atomic_store(&volume_notice_requested, true);
    } else if (kind == UI_LEVEL_BRIGHTNESS) {
        effective_brightness = brightness_target(value, 0U, false);
        atomic_store(&requested_brightness, effective_brightness);
    }
}

static void request_unbind(void)
{
    atomic_store(&unbind_requested, true);
}

static bool set_recording(bool pressed, bool touch)
{
    if (!atomic_load(&online) || atomic_load(&conversation_lost) || atomic_load(&voice_cancel_pending)) return false;
    if (pressed) {
        if (recording || !ui_conversation_can_record()) return false;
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
    touch_recording = false;
    atomic_store(&listening_ready, false);
    atomic_store(&voice_cancel_pending, true);
}

static void poll_voice(uint32_t now_ms)
{
    static uint32_t started_at;
    static int action;

    /* Cancellation must preempt a pending release, even if the queue is full. */
    if (atomic_load(&voice_cancel_pending)) {
        while (tal_queue_fetch(voice_queue, &action, 0) == OPRT_OK) {}
        action = VOICE_NONE;
        (void)ai_mode_handle_key(TDL_BUTTON_PRESS_SINGLE_CLICK, NULL);
        atomic_store(&voice_cancel_pending, false);
        return;
    }
    if (!atomic_load(&online) || atomic_load(&conversation_lost)) return;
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
        [UI_APP_ALBUM] = "album", [UI_APP_ENCODER_SOUND] = "encoder_sound",
        [UI_APP_ENCODER_TONE] = "encoder_tone",
    };
    PR_NOTICE("[ENCODER] event=%s page=%s held_ms=%u", event, names[page], (unsigned)held_ms);
}

static UI_APP_PAGE_T encoder_hold_destination(UI_APP_PAGE_T page)
{
    switch (page) {
    case UI_APP_HOME:
    case UI_APP_VOLUME:
    case UI_APP_BRIGHTNESS:
    case UI_APP_NET:
    case UI_APP_OTA:
        return UI_APP_SETTINGS;
    case UI_APP_SETTINGS:
    case UI_APP_GAME:
        return UI_APP_HOME;
    case UI_APP_ENCODER_SOUND:
        return UI_APP_VOLUME;
    case UI_APP_ENCODER_TONE:
        return UI_APP_ENCODER_SOUND;
    case UI_APP_TAKEPHOTO:
        return ui_app_photo_return_page();
    case UI_APP_ALBUM:
        return UI_APP_TAKEPHOTO;
    default:
        return UI_APP_PAGE_COUNT;
    }
}

static bool show_encoder_hold_hint(UI_HOLD_ICON_T kind)
{
    if (encoder_hold_mask == NULL) {
        encoder_hold_mask = lv_obj_create(lv_layer_top());
        if (encoder_hold_mask == NULL) return false;
        lv_obj_remove_style_all(encoder_hold_mask);
        lv_obj_remove_flag(encoder_hold_mask, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(encoder_hold_mask, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(encoder_hold_mask, lv_pct(100), lv_pct(100));
        lv_obj_center(encoder_hold_mask);
        lv_obj_set_style_bg_color(encoder_hold_mask, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(encoder_hold_mask, LV_OPA_70, 0);
        encoder_hold_icon = ui_hold_icon_create(encoder_hold_mask);
        if (encoder_hold_icon == NULL) {
            lv_obj_delete(encoder_hold_mask);
            encoder_hold_mask = NULL;
            return false;
        }
    }
    ui_hold_icon_set(encoder_hold_icon, kind);
    lv_obj_move_foreground(encoder_hold_mask);
    lv_obj_remove_flag(encoder_hold_mask, LV_OBJ_FLAG_HIDDEN);
    lv_refr_now(lv_display_get_default());
    return true;
}

static void hide_encoder_hold_hint(void)
{
    if (encoder_hold_mask != NULL) lv_obj_add_flag(encoder_hold_mask, LV_OBJ_FLAG_HIDDEN);
}

static void handle_encoder(lv_timer_t *timer)
{
    (void)timer;
    static UI_APP_PAGE_T pressed_page;
    static UI_APP_PAGE_T hold_destination;
    static uint32_t pressed_at, power_off_at;
    static bool down, handled, ignore_clicks, navigation_hint;
    static bool power_hold_triggered, power_off_pending;
    if (!ui_app_is_ready()) return;

#ifdef ENABLE_LVGL_ENCODER
    poll_tone_preview();
#endif
    TDL_ENCODER_EVENT_T event;
    while (tal_queue_fetch(encoder_queue, &event, 0) == OPRT_OK) {
        lv_display_trigger_activity(lv_display_get_default());
        UI_APP_PAGE_T page = ui_app_get_page();
        switch (event.type) {
#ifdef ENABLE_LVGL_ENCODER
        case TDL_ENCODER_EVENT_ROTATE:
            encoder_turned();
            play_encoder_sound();
            break;
#endif
        case TDL_ENCODER_EVENT_BUTTON_DOWN:
            pressed_page = page;
            pressed_at = lv_tick_get();
            down = true;
            navigation_hint = false;
            hold_destination = UI_APP_PAGE_COUNT;
            power_hold_triggered = false;
            hide_encoder_hold_hint();
            handled = page == UI_APP_HOME && ui_home_activity();
            ignore_clicks = handled;
            if (handled) log_encoder_event(page, "wake_gif", 0);
            break;
        case TDL_ENCODER_EVENT_BUTTON_UP:
            down = false;
            if (power_hold_triggered) {
                navigation_hint = false;
                hold_destination = UI_APP_PAGE_COUNT;
                hide_encoder_hold_hint();
                handled = true;
                ignore_clicks = true;
            } else if (navigation_hint) {
                UI_APP_PAGE_T target = hold_destination;
                navigation_hint = false;
                hold_destination = UI_APP_PAGE_COUNT;
                hide_encoder_hold_hint();
                if (target != UI_APP_PAGE_COUNT) {
                    log_encoder_event(page, "long_press_3s", lv_tick_elaps(pressed_at));
                    ui_app_show_page(target);
                    handled = true;
                    ignore_clicks = true;
                }
            }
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
            if (!power_hold_triggered) ignore_clicks = false;
            break;
        case TDL_ENCODER_EVENT_BUTTON_SINGLE_CLICK:
            if (ignore_clicks) {
                ignore_clicks = false;
                break;
            }
            if (page == UI_APP_HOME) {
                log_encoder_event(page, "single_click", 0);
                if (!desk_buddy_ui_is_online()) {
                    ui_home_show_notice("设备未联网");
#ifdef ENABLE_DESK_BUDDY_CAMERA
                } else if (ui_album_recognition_busy()) {
                    ui_home_show_notice("正在识图");
#endif
                } else {
                    atomic_store(&conversation, UI_CONVERSATION_STANDBY);
                    ui_conversation_start();
                }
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

    if (down) lv_display_trigger_activity(lv_display_get_default());
    update_backlight();
#if defined(ENABLE_WIFI) && ENABLE_WIFI
    if (atomic_load(&wifi_interval) && (ui_app_get_page() != UI_APP_HOME ||
        lv_display_get_inactive_time(lv_display_get_default()) < HOME_DIM_MS)) {
        request_wifi_power(0);
    }
#endif

    if (power_off_pending && lv_tick_elaps(power_off_at) >= POWER_OFF_HINT_MS) {
        power_off_pending = false;
        if (ui_ota_is_updating() || atomic_load(&charging_state)) hide_encoder_hold_hint();
        else atomic_store(&shutdown_requested, true);
    }

    if (!down || ui_app_get_page() != pressed_page) {
        if (navigation_hint) {
            navigation_hint = false;
            hide_encoder_hold_hint();
        }
        return;
    }

    UI_APP_PAGE_T page = ui_app_get_page();
    uint32_t held_ms = lv_tick_elaps(pressed_at);

    if (!power_hold_triggered && held_ms >= POWER_HOLD_MS) {
        power_hold_triggered = true;
        navigation_hint = false;
        hold_destination = UI_APP_PAGE_COUNT;
        handled = true;
        ignore_clicks = true;
        if (recording) {
            cancel_voice();
            recording = false;
        }
        log_encoder_event(page, "power_hold_5s", held_ms);
        show_encoder_hold_hint(UI_HOLD_POWER);
        if (atomic_load(&charging_state)) {
            PR_NOTICE("[POWER] Encoder shutdown blocked while charging");
        } else if (ui_ota_is_updating()) {
            PR_NOTICE("[POWER] Encoder shutdown blocked while OTA updating");
        } else {
            power_off_pending = true;
            power_off_at = lv_tick_get();
        }
    }
    if (handled) return;

    UI_APP_PAGE_T destination = page == pressed_page ? encoder_hold_destination(page) :
                                                    UI_APP_PAGE_COUNT;
    if (navigation_hint && destination == UI_APP_PAGE_COUNT) {
        navigation_hint = false;
        hold_destination = UI_APP_PAGE_COUNT;
        hide_encoder_hold_hint();
    }
    if (!navigation_hint && destination != UI_APP_PAGE_COUNT && held_ms >= NAV_HOLD_MS) {
        UI_HOLD_ICON_T icon = page == UI_APP_HOME ? UI_HOLD_SETTINGS :
                              destination == UI_APP_HOME ? UI_HOLD_HOME : UI_HOLD_BACK;
        hold_destination = destination;
        navigation_hint = show_encoder_hold_hint(icon);
        if (!navigation_hint) hold_destination = UI_APP_PAGE_COUNT;
    }
    if (page == UI_APP_CONVERSATION && held_ms >= TALK_HOLD_MS) {
        log_encoder_event(page, "hold_to_talk", lv_tick_elaps(pressed_at));
        set_recording(true, false);
        handled = true;
        ignore_clicks = true;
    }
}

#ifdef ENABLE_DESK_BUDDY_ADC_CALIBRATION_DISPLAY
static void refresh_home_adc(const TDL_POWER_BATTERY_STATUS_T *status)
{
    static const char *const levels[] = {
        [TDL_BATTERY_LEVEL_UNKNOWN] = "--", [TDL_BATTERY_LEVEL_LOW] = "LOW",
        [TDL_BATTERY_LEVEL_LIMITED] = "1/4", [TDL_BATTERY_LEVEL_NORMAL] = "1/2",
        [TDL_BATTERY_LEVEL_HIGH] = "FULL",
    };
    const char *icon = status->supply == TDL_POWER_SUPPLY_CHARGING ? "CHG" :
                       status->supply == TDL_POWER_SUPPLY_EXTERNAL_LIKELY ? "USB?" :
                       (unsigned)status->level <= TDL_BATTERY_LEVEL_HIGH ? levels[status->level] : "--";
    const char *charge = !status->charger_valid ? "?" : status->charger_active ? "1" : "0";
    const TDL_POWER_ADC_DIAGNOSTICS_T *adc = &status->adc;
    char text[160];
    if (!adc->raw_count || !status->voltage_mv) {
        snprintf(text, sizeof(text), "ADC unavailable\nCHG %s    ICON %s", charge, icon);
    } else {
        char raw[4][12] = {"-", "-", "-", "-"};
        for (unsigned i = 0; i < adc->raw_count && i < 4U; ++i) {
            snprintf(raw[i], sizeof(raw[i]), "%u", (unsigned)adc->raw[i]);
        }
        snprintf(text, sizeof(text),
                 "IN %u    VREF %u mV\nVDD %u    FILT %u mV\nRAW %s %s %s %s\nCHG %s    ICON %s",
                 (unsigned)adc->input_mv, (unsigned)adc->reference_mv, (unsigned)adc->instant_mv,
                 (unsigned)status->voltage_mv, raw[0], raw[1], raw[2], raw[3], charge, icon);
    }
    ui_home_show_adc(text);
}
#endif

static void refresh_battery(void)
{
    static const UI_STATUS_BATTERY_LEVEL_T bands[] = {
        [TDL_BATTERY_LEVEL_LOW] = UI_STATUS_BATTERY_LOW,
        [TDL_BATTERY_LEVEL_LIMITED] = UI_STATUS_BATTERY_QUARTER,
        [TDL_BATTERY_LEVEL_NORMAL] = UI_STATUS_BATTERY_HALF,
        [TDL_BATTERY_LEVEL_HIGH] = UI_STATUS_BATTERY_FULL,
    };
    TDL_POWER_BATTERY_STATUS_T status = {0};
    if (!power || tdl_power_battery_get_status(power, &status) != OPRT_OK) {
#ifdef ENABLE_DESK_BUDDY_ADC_CALIBRATION_DISPLAY
        if (ui_app_get_page() == UI_APP_HOME) ui_home_show_adc("Battery status unavailable");
#endif
        return;
    }
#ifdef ENABLE_DESK_BUDDY_ADC_CALIBRATION_DISPLAY
    if (ui_app_get_page() == UI_APP_HOME) refresh_home_adc(&status);
#endif

    bool charging = status.supply == TDL_POWER_SUPPLY_CHARGING;
    atomic_store(&charging_state, charging);
    if (status.supply == TDL_POWER_SUPPLY_EXTERNAL_LIKELY) {
        ui_status_bar_set_battery_level(UI_STATUS_BATTERY_EXTERNAL);
    } else if (status.level > TDL_BATTERY_LEVEL_UNKNOWN && status.level <= TDL_BATTERY_LEVEL_HIGH) {
        ui_status_bar_set_battery_level(bands[status.level]);
    }
    ui_status_bar_set_battery_charging(charging);
    home_low_battery = status.supply == TDL_POWER_SUPPLY_BATTERY_LIKELY && status.level == TDL_BATTERY_LEVEL_LOW;
    ui_home_set_power_hint(charging, home_low_battery);

#if defined(ENABLE_DESK_BUDDY_POWER_CONTROL) && ENABLE_DESK_BUDDY_POWER_CONTROL
    /* A cached sample may be read twice. Never count it twice for shutdown. */
    static uint32_t last_sample;
    static unsigned low_battery_samples;
    if (status.sample_id == last_sample) return;
    last_sample = status.sample_id;
    if (status.charger_valid && !status.charger_active && !charging &&
        status.voltage_mv && status.voltage_mv <= low_battery_mv) {
        if (++low_battery_samples >= 3U) {
            low_battery_samples = 0U;
            if (!atomic_exchange(&shutdown_requested, true)) {
                PR_WARN("[POWER] Low battery shutdown: %u mV", (unsigned)status.voltage_mv);
            }
        }
    } else {
        low_battery_samples = 0U;
    }
#endif
}

static void bind_transition(int from, int to)
{
    if (!atomic_compare_exchange_strong(&bind_phase, &from, to)) return;
    if (to == BIND_PAIRING) atomic_store(&bind_open, true);
    atomic_store(&bind_changed, true);
}

static int pairing_begin(void *data)
{
    (void)data;
    bind_transition(BIND_LISTENING, BIND_PAIRING);
    bind_transition(BIND_FAILED, BIND_PAIRING);
    return OPRT_OK;
}

static int pairing_end(void *data)
{
    (void)data;
    /* BLE normally disconnects once credentials have been handed to Wi-Fi. */
    bind_transition(BIND_PAIRING, BIND_FAILED);
    return OPRT_OK;
}

static int join_failed(void *data)
{
    (void)data;
    bind_transition(BIND_JOINING, BIND_FAILED);
    return OPRT_OK;
}

static void refresh_pairing(UI_APP_PAGE_T page)
{
    if (!atomic_exchange(&bind_changed, false)) return;
    bool open = atomic_exchange(&bind_open, false);
    int phase = atomic_load(&bind_phase);
    if (phase == BIND_LISTENING || phase == BIND_INACTIVE || ui_ota_is_updating()) return;
    /* Only a new attempt may open the page. Late results after timeout stay in the background. */
    if (open) ui_net_config_start();
    else if (page != UI_APP_NET_CONFIG || !ui_net_config_waiting()) return;
    if (phase == BIND_PAIRING || phase == BIND_JOINING) {
        /* Stage markers, not an elapsed-time estimate. */
        ui_net_config_set_progress(phase == BIND_PAIRING ? 25U : 60U);
    } else if (phase == BIND_FAILED || phase == BIND_CONNECTED) {
        if (phase == BIND_CONNECTED) ui_net_config_connected();
        else ui_net_config_set_state(UI_NET_CONFIG_FAILED);
    }
}

static void refresh_conversation(UI_APP_PAGE_T page, bool connected)
{
    bool lost = atomic_exchange(&conversation_lost, false);
    if (lost || (page == UI_APP_CONVERSATION && !connected)) {
        atomic_store(&conversation, UI_CONVERSATION_TIMEOUT);
        cancel_voice();
        if (page == UI_APP_CONVERSATION) ui_app_show_home();
    } else if (page == UI_APP_CONVERSATION) {
        ui_conversation_set_state(atomic_load(&conversation));
    } else if (recording) {
        cancel_voice();
    }
}

static void refresh_ui(lv_timer_t *timer)
{
    (void)timer;
    if (!ui_app_is_ready()) return;
    refresh_battery();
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
    refresh_pairing(page);
#if defined(ENABLE_WIFI) && ENABLE_WIFI
    update_wifi_power();
#endif

    if (page == UI_APP_HOME) ui_home_tick();
    refresh_conversation(page, connected);
    if (page != UI_APP_HOME && !recording && !atomic_load(&unbind_requested) &&
        lv_display_get_inactive_time(lv_display_get_default()) >= IDLE_RETURN_MS && !ai_audio_player_is_playing()) {
        ui_app_idle_return_home();
    }

#ifdef ENABLE_LVGL_ENCODER
    uint32_t now_ms = (uint32_t)tal_system_get_millisecond();
    save_encoder_sound(now_ms);
#endif
}

static void poll_levels(uint32_t now_ms)
{
    OPERATE_RET rt = OPRT_OK;
    static int volume = -1;
    static bool volume_commit;
    static uint32_t volume_changed_at;
    static int previewed_volume = -1;
    static uint32_t last_preview_at;
    static uint32_t last_report_at;

    int brightness = atomic_exchange(&requested_brightness, -1);
    if (brightness >= 0) disp_set_backlight(lv_display_get_default(), (uint8_t)brightness);

    int request = atomic_exchange(&requested_volume, -1);
    if (request >= 0) {
        volume = request & VOLUME_VALUE_MASK;
        volume_commit = (request & VOLUME_COMMIT_FLAG) != 0;
        volume_changed_at = now_ms;
    }

    if (volume >= 0) {
        int committed = atomic_load(&committed_volume);
        if (committed < 0) {
            committed = desk_buddy_chat_get_volume();
            atomic_store(&committed_volume, committed);
        }

        if (volume_commit && now_ms - volume_changed_at >= VOLUME_SAVE_DELAY_MS) {
            bool changed = volume != committed;
            if (desk_buddy_chat_set_volume(volume) == OPRT_OK) {
                atomic_store(&committed_volume, volume);
                atomic_store(&volume_report_pending, true);
                bool play_notice = changed && volume > 0U &&
                                   ui_app_get_page() != UI_APP_CONVERSATION &&
                                   !ai_audio_player_is_playing() &&
                                   atomic_exchange(&volume_notice_requested, false);
                if (play_notice) {
                    uint32_t size = (uintptr_t)volume_notice_mp3_end - (uintptr_t)volume_notice_mp3;
                    TUYA_CALL_ERR_LOG(ai_audio_play_data(AI_AUDIO_CODEC_MP3,
                                                        (uint8_t *)volume_notice_mp3, size));
                }
            } else {
                PR_WARN("[LEVEL] CI3422 volume update failed");
                (void)ai_audio_player_set_vol(committed);
                desk_buddy_ui_sync_volume();
            }
            volume = -1;
            volume_commit = false;
            previewed_volume = -1;
            atomic_store(&volume_notice_requested, false);
        } else if (!volume_commit && volume != previewed_volume &&
                   (last_preview_at == 0U || now_ms - last_preview_at >= VOLUME_PREVIEW_INTERVAL_MS)) {
            last_preview_at = now_ms;
            if (ai_audio_player_set_vol(volume) == OPRT_OK) previewed_volume = volume;
        }
    }

    if (atomic_load(&volume_report_pending) && atomic_load(&online) &&
        (last_report_at == 0U || now_ms - last_report_at >= VOLUME_REPORT_RETRY_MS)) {
        last_report_at = now_ms;
        if (ai_audio_volume_upload() == OPRT_OK) {
            atomic_store(&volume_report_pending, false);
        } else {
            PR_WARN("[LEVEL] Volume report failed");
        }
    }
}

static void drain_encoder_queue(void)
{
    TDL_ENCODER_EVENT_T event;

    if (encoder_queue == NULL) return;
    while (tal_queue_fetch(encoder_queue, &event, 0) == OPRT_OK) {
    }
}

static void wait_for_power_wake(void)
{
    bool released = false;
    bool pressing = false;
    uint32_t pressed_at = 0U;
    uint32_t last_log = (uint32_t)tal_system_get_millisecond();

    PR_NOTICE("[POWER] Main latch released; release key and hold 5 s to wake");
    for (;;) {
        uint32_t now = (uint32_t)tal_system_get_millisecond();
        bool pressed = encoder_button_pressed();

        if (!released) {
            if (!pressed) {
                released = true;
                PR_NOTICE("[POWER] Power key released; hold 5 s to wake");
            }
        } else if (!pressed) {
            pressing = false;
        } else if (!pressing) {
            pressing = true;
            pressed_at = now;
            PR_NOTICE("[POWER] Wake key pressed");
        } else if (now - pressed_at >= POWER_HOLD_MS) {
            PR_NOTICE("[POWER] Wake 5 s reached");
            break;
        }

        if (now - last_log >= 1000U) {
            last_log = now;
            unsigned held = pressing ? (unsigned)(now - pressed_at) : 0U;
            PR_NOTICE("[POWER] soft-off wait: button=%u released=%u held=%u ms",
                      (unsigned)pressed, (unsigned)released, held);
        }
        tal_system_sleep(10U);
    }
}

static void perform_power_off(void)
{
    TDL_CHG_STATE_E charge_state = TDL_CHG_DISCHARGE;
    bool charging = atomic_load(&charging_state);
    if (power != NULL && tdl_power_charger_get_state(power, &charge_state) == OPRT_OK) {
        charging = charging || charge_state == TDL_CHG_CHARGING;
    }
    if (charging) {
        PR_NOTICE("[POWER] Shutdown blocked while charging");
        return;
    }
    if (power == NULL) {
        PR_WARN("[POWER] Power handle unavailable");
        return;
    }
#if !defined(ENABLE_DESK_BUDDY_POWER_CONTROL) || !ENABLE_DESK_BUDDY_POWER_CONTROL
    PR_NOTICE("[POWER] Power control disabled");
    return;
#endif

    PR_NOTICE("[POWER] Power off requested");
#ifdef ENABLE_MOTION_SC7A20
    desk_buddy_motion_suspend();
#endif
    (void)ai_audio_player_stop(AI_AUDIO_PLAYER_ALL);
#ifdef ENABLE_DESK_BUDDY_CAMERA
    desk_buddy_camera_set_page_visible(false);
    desk_buddy_camera_poll();
#endif
    lv_vendor_stop();
    lv_display_t *display = lv_display_get_default();
    uint8_t brightness = brightness_target(ui_level_page_get_value(UI_LEVEL_BRIGHTNESS), 0U, false);
    effective_brightness = brightness;
    atomic_store(&requested_brightness, -1);
    if (display != NULL) disp_set_backlight(display, 0U);

    OPERATE_RET rt = tdl_power_domain_set(power, TDL_PWR_DOMAIN_MAIN, FALSE);
    if (rt != OPRT_OK) {
        PR_WARN("[POWER] Main latch release failed: %d", rt);
        if (display != NULL) disp_set_backlight(display, brightness);
        lv_vendor_start(4U, 8U * 1024U);
        return;
    }

    /* Battery power disappears here. USB/external power keeps the MCU alive,
     * so wait for a fresh 5 s press before relatching and resuming the UI. */
#if defined(ENABLE_WIFI) && ENABLE_WIFI
    atomic_store(&wifi_soft_off, true);
    request_wifi_power(3);
#endif
    wait_for_power_wake();
#if defined(ENABLE_WIFI) && ENABLE_WIFI
    atomic_store(&wifi_soft_off, false);
    request_wifi_power(0);
#endif

    rt = tdl_power_domain_set(power, TDL_PWR_DOMAIN_MAIN, TRUE);
    if (rt != OPRT_OK) {
        PR_WARN("[POWER] Main latch re-arm failed: %d", rt);
    }

    drain_encoder_queue();
    lv_vendor_disp_lock();
    lv_display_trigger_activity(display);
    hide_encoder_hold_hint();
    release_encoder();
    lv_vendor_disp_unlock();

#ifdef ENABLE_DESK_BUDDY_CAMERA
    if (ui_app_get_page() == UI_APP_TAKEPHOTO) {
        desk_buddy_camera_set_page_visible(true);
    }
#endif

    if (display != NULL) disp_set_backlight(display, brightness);
    lv_vendor_start(4U, 8U * 1024U);
    PR_NOTICE("[POWER] UI resumed after soft shutdown");
}

static void poll_peripherals(void *arg)
{
    OPERATE_RET rt;
    (void)arg;
#ifdef ENABLE_MOTION_SC7A20
    bool motion_ready = false;
#endif
    for (;;) {
        if (atomic_exchange(&shutdown_requested, false)) {
            perform_power_off();
        }
        /* Soft shutdown can block until the next long press. */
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
        poll_levels(now_ms);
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
    return board_power_start();
}

OPERATE_RET desk_buddy_ui_init(const char *product_id, const char *uuid)
{
    OPERATE_RET rt;
    lv_vendor_init(DISPLAY_NAME);
    encoder = tdl_encoder_find_dev(ENCODER_NAME);
    power = tdl_power_find(POWER_NAME);
    TDL_POWER_INFO_T power_info = {0};
    if (power != NULL && tdl_power_get_info(power, &power_info) == OPRT_OK &&
        power_info.battery.v_critical_mv > 0U) {
        low_battery_mv = power_info.battery.v_critical_mv;
    }
    lv_display_t *display = lv_display_get_default();
    if (display == NULL) return OPRT_COM_ERROR;
    TUYA_CALL_ERR_RETURN(tal_queue_create_init(&voice_queue, sizeof(int), 8));
    TUYA_CALL_ERR_RETURN(tal_queue_create_init(&encoder_queue, sizeof(TDL_ENCODER_EVENT_T), 16));
    if (encoder == NULL) return OPRT_COM_ERROR;
    TUYA_CALL_ERR_RETURN(tdl_encoder_set_callback(encoder, encoder_event_cb, NULL));

    lv_vendor_disp_lock();
    /* Startup and boot animation intentionally use a white base. It is switched
     * back to black once the boot animation finishes. */
    lv_obj_t *screen = lv_screen_active();
    if (screen != NULL) {
        lv_obj_set_style_bg_color(screen, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
        lv_obj_invalidate(screen);
    }
    ui_level_page_set_value(UI_LEVEL_BRIGHTNESS, DESK_BUDDY_DISPLAY_BRIGHTNESS);
    ui_level_page_set_changed_cb(level_changed);
#ifdef ENABLE_LVGL_ENCODER
    load_encoder_sound();
    ui_level_page_set_encoder_sound((encoder_sound_saved & ENCODER_SOUND_ENABLED) != 0U,
                                    encoder_sound_saved & ~ENCODER_SOUND_ENABLED);
    ui_level_page_set_encoder_sound_cb(encoder_sound_changed);
#endif
    ui_conversation_set_hold_cb(touch_record);
    ui_network_set_unbind_cb(request_unbind);
    ui_ota_page_set_check_cb(request_ota_check);
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_BLE_PAIR_BEGIN, "buddy_pair", pairing_begin, SUBSCRIBE_TYPE_NORMAL));
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_BLE_PAIR_END, "buddy_pair", pairing_end, SUBSCRIBE_TYPE_NORMAL));
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_WIFI_JOIN_FAILED, "buddy_pair", join_failed, SUBSCRIBE_TYPE_NORMAL));
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_ACTIVATE_FAILED, "buddy_pair", join_failed, SUBSCRIBE_TYPE_NORMAL));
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
    if (status_timer != NULL && encoder_timer != NULL) {
        ui_app_start();
        lv_refr_now(display);
    } else {
        if (status_timer != NULL) lv_timer_delete(status_timer);
        if (encoder_timer != NULL) lv_timer_delete(encoder_timer);
    }
    lv_vendor_disp_unlock();
    if (status_timer == NULL || encoder_timer == NULL) return OPRT_MALLOC_FAILED;

    disp_set_backlight(display, DESK_BUDDY_DISPLAY_BRIGHTNESS);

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
#if defined(ENABLE_WIFI) && ENABLE_WIFI
    start_wifi_power_task();
#endif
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
#if defined(ENABLE_WIFI) && ENABLE_WIFI
    if (!connected && !atomic_load(&wifi_soft_off)) request_wifi_power(0);
#endif
    if (connected) {
        atomic_store(&volume_report_pending, true);
        bind_transition(BIND_JOINING, BIND_CONNECTED);
        bind_transition(BIND_FAILED, BIND_CONNECTED);
    }
    if (!connected && atomic_load(&display_ready)) {
        if (ui_app_get_page() == UI_APP_CONVERSATION) atomic_store(&conversation_lost, true);
        lv_vendor_disp_lock();
        ui_ota_check_disconnected();
        lv_vendor_disp_unlock();
    }
}

bool desk_buddy_ui_is_online(void)
{
    return atomic_load(&online);
}

void desk_buddy_ui_pairing_listen(void)
{
    atomic_store(&bind_phase, BIND_LISTENING);
}

void desk_buddy_ui_pairing_token_received(void)
{
    if (atomic_exchange(&bind_phase, BIND_JOINING) != BIND_PAIRING) atomic_store(&bind_open, true);
    atomic_store(&bind_changed, true);
}

void desk_buddy_ui_sync_volume(void)
{
    int volume = desk_buddy_chat_get_volume();
    atomic_store(&display_volume, volume);
    atomic_store(&committed_volume, volume);
}

void desk_buddy_ui_set_camera_connector(unsigned connector)
{
#ifdef ENABLE_DESK_BUDDY_CAMERA
    if (connector != 3U && connector != 4U) return;
    /* Serialize with the UI timer and never relight a hidden page. */
    lv_vendor_disp_lock();
    if (flash_connector != connector) {
        flash_connector = connector;
        if (flash_active) flash_set(true);
    }
    lv_vendor_disp_unlock();
#else
    (void)connector;
#endif
}

void desk_buddy_ui_ota_started(const char *version)
{
    if (!atomic_load(&display_ready)) return;
    lv_vendor_disp_lock();
    if (version != NULL) ui_ota_set_versions(NULL, version);
    ui_ota_set_progress(0U);
    ui_app_show_ota();
    lv_vendor_disp_unlock();
}

void desk_buddy_ui_ota_progress(uint8_t progress)
{
    if (!atomic_load(&display_ready)) return;
    lv_vendor_disp_lock();
    if (ui_ota_is_updating() && progress > ui_ota_get_progress()) ui_ota_set_progress(progress);
    lv_vendor_disp_unlock();
}

void desk_buddy_ui_ota_finished(void)
{
    if (!atomic_load(&display_ready)) return;
    lv_vendor_disp_lock();
    if (ui_ota_is_updating()) ui_ota_set_progress(100U);
    lv_vendor_disp_unlock();
}

void desk_buddy_ui_ota_failed(void)
{
    if (!atomic_load(&display_ready)) return;
    lv_vendor_disp_lock();
    if (ui_ota_is_updating()) ui_ota_set_state(UI_OTA_FAILED);
    lv_vendor_disp_unlock();
}

void desk_buddy_ui_chat_event(const AI_NOTIFY_EVENT_T *event)
{
#ifdef ENABLE_DESK_BUDDY_CAMERA
    desk_buddy_camera_chat_event(event);
    ui_album_chat_event(event);
#endif
    if (!atomic_load(&online) || atomic_load(&conversation_lost) || atomic_load(&voice_cancel_pending) ||
        ui_app_get_page() != UI_APP_CONVERSATION) return;
    UI_CONVERSATION_STATE_T state;
    int initial = atomic_load(&conversation);
    if (initial == UI_CONVERSATION_TIMEOUT || initial == UI_CONVERSATION_STANDBY) return;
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
    atomic_compare_exchange_strong(&conversation, &initial, state);
}
