#include "desk_buddy_factory.h"

#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "board_com_api.h"
#include "tdl_led_manage.h"
#include "tdl_power_manage.h"
#include "lv_port_disp.h"
#include "tal_network_register.h"
#include "cJSON.h"
#include "lv_vendor.h"
#include "tal_api.h"
#include "tal_cli.h"
#include "tal_network.h"
#include "tdl_audio_manage.h"
#include "tdl_encoder_manage.h"
#include "tkl_wifi.h"
#include "tuya_config.h"

enum {
    FACTORY_COMMAND_PORT = 5560,
    FACTORY_DISCOVERY_PORT = 5565,
    FACTORY_FRAME_OVERHEAD = 10,
    FACTORY_MAX_PAYLOAD = 384,
    DISCOVERY_INTERVAL_MS = 1000,
    DISCOVERY_TIMEOUT_MS = 60000,
    SESSION_TIMEOUT_MS = 180000,
    POLL_MS = 10,
    LED_INTERVAL_MS = 500,
    AUDIO_FRAME_BYTES = 640,
    AUDIO_FRAME_MS = 20,
    AUDIO_BYTES_PER_SEC = 32000,
    AUDIO_MIN_PEAK = 256,
    AUDIO_DRAIN_MS = 500,
    FACTORY_CMD_LED = 0x0001,
    FACTORY_CMD_KEY = 0x0003,
    FACTORY_CMD_MAC = 0x0013,
    FACTORY_CMD_WIFI_RSSI = 0x002B,
    FACTORY_CMD_INFO = 0x002C,
    FACTORY_CMD_RECORD = 0x0034,
    FACTORY_CMD_VALUE = 0x0035,
    FACTORY_CMD_RSSI = 0x0103,
    FACTORY_CMD_EXIT = 0xFF01,
    FACTORY_CMD_ENTER = 0xFF02,
    FACTORY_CMD_BOOL = 0xFF03,
    FACTORY_CMD_DISCOVERY = 0xFF10,
};

static const char completed_key[] = "watch_mf_done";
static const char factory_name[] = PROJECT_NAME;
static const char ok_json[] = "{\"ret\":true}";
static const char factory_ssid[] = DESK_BUDDY_FACTORY_SSID;
static const char factory_password[] = DESK_BUDDY_FACTORY_PASSWORD;
/* No capacity query in the generic storage API. Zero denotes unknown. */
static const unsigned flash_mib = 0;
enum { LIGHT_1 = 1, LIGHT_2 = 2 };

typedef struct {
    int fd;
    TUYA_IP_ADDR_T peer;
    uint16_t peer_port;
    uint32_t last_request;
    uint32_t last_blink;
    uint32_t audio_due;
    uint8_t led_mode;
    unsigned flash_mask;
    bool active;
    bool completed;
    bool watch_key;
    bool key_down;
    TDL_ENCODER_HANDLE encoder;
    TDL_AUDIO_HANDLE_T audio;
    bool pcm_playback;
    bool audio_fault;
    size_t audio_played;
    unsigned audio_length;
    unsigned audio_peak;
    TDL_LED_HANDLE_T leds[2];
    TDL_POWER_HANDLE power;
    uint32_t critical_mv;
    uint32_t last_power_check;
    lv_obj_t *screen;
    lv_obj_t *status;
    char mac[13];
} FACTORY_SESSION_T;

/* Only the audio callback writes the capture buffer. Publish committed bytes
 * after copying, and close the TDL stream before freeing the buffer. */
static struct {
    uint8_t *data;
    size_t capacity;
    atomic_uint used;
    atomic_uint peak;
    atomic_bool recording;
} capture;

static uint32_t now_ms(void)
{
    return (uint32_t)tal_system_get_millisecond();
}

static uint8_t checksum(const uint8_t *data, size_t len)
{
    uint8_t sum = 0;
    for (size_t i = 0; i < len; ++i) sum = (uint8_t)(sum + data[i]);
    return sum;
}

static bool parse_frame(const uint8_t *data, size_t len, uint16_t *cmd, size_t *payload_len)
{
    if (len < FACTORY_FRAME_OVERHEAD || len > FACTORY_FRAME_OVERHEAD + FACTORY_MAX_PAYLOAD ||
        data[0] != 0x55 || data[1] != 0xAA || data[3] != 0xF0 || data[6] != 1) return false;
    size_t length = ((size_t)data[4] << 8) | data[5];
    if (length != len - 7 || checksum(data, len - 1) != data[len - 1]) return false;
    *cmd = ((uint16_t)data[7] << 8) | data[8];
    *payload_len = length - 3;
    return true;
}

static bool send_frame(int fd, TUYA_IP_ADDR_T ip, uint16_t port, uint16_t cmd, const char *payload, bool nul)
{
    uint8_t frame[FACTORY_FRAME_OVERHEAD + FACTORY_MAX_PAYLOAD];
    size_t payload_len = strlen(payload) + (nul ? 1U : 0U);
    if (payload_len > FACTORY_MAX_PAYLOAD) return false;
    size_t len = payload_len + 3;
    const uint8_t header[] = {0x55, 0xAA, 0, 0xF0, len >> 8, len & 0xFF, 1, cmd >> 8, cmd & 0xFF};
    memcpy(frame, header, sizeof(header));
    memcpy(frame + sizeof(header), payload, payload_len);
    size_t end = sizeof(header) + payload_len;
    frame[end] = checksum(frame, end);
    return tal_net_send_to(fd, frame, end + 1, ip, port) == (int)(end + 1);
}

static void capture_pcm(TDL_AUDIO_FRAME_FORMAT_E format, TDL_AUDIO_STATUS_E status,
                        uint8_t *data, uint32_t len)
{
    (void)status;
    if (format != TDL_AUDIO_FRAME_FORMAT_PCM || data == NULL ||
        !atomic_load_explicit(&capture.recording, memory_order_acquire)) return;
    unsigned used = atomic_load_explicit(&capture.used, memory_order_relaxed);
    size_t copied = capture.capacity - used;
    if (copied > len) copied = len;
    copied &= ~(size_t)1;
    if (!copied) return;
    unsigned peak = atomic_load_explicit(&capture.peak, memory_order_relaxed);
    for (size_t i = 0; i < copied; i += 2) {
        int sample = (int16_t)((uint16_t)data[i] | ((uint16_t)data[i + 1] << 8));
        unsigned magnitude = sample < 0 ? (unsigned)-sample : (unsigned)sample;
        if (magnitude > peak) peak = magnitude;
    }
    atomic_store_explicit(&capture.peak, peak, memory_order_relaxed);
    if (capture.data) memcpy(capture.data + used, data, copied);
    atomic_store_explicit(&capture.used, used + copied, memory_order_release);
}

static void stop_audio(FACTORY_SESSION_T *session)
{
    if (session->audio == NULL) return;
    atomic_store(&capture.recording, false);
    if (tdl_audio_close(session->audio) != OPRT_OK) {
        session->audio_fault = true;
        PR_ERR("[FACTORY] Audio close failed");
        return;
    }
    if (capture.data) tal_free(capture.data);
    capture.data = NULL;
    session->audio = NULL;
}

static bool start_audio(FACTORY_SESSION_T *session, const cJSON *json)
{
    const cJSON *mic = cJSON_GetObjectItemCaseSensitive(json, "mic");
    const cJSON *seconds = cJSON_GetObjectItemCaseSensitive(json, "sec");
    if (session->audio != NULL || capture.data || !cJSON_IsNumber(mic) || mic->valuedouble != 0 ||
        !cJSON_IsNumber(seconds) || seconds->valuedouble != seconds->valueint ||
        seconds->valueint < 1 || seconds->valueint > 3) return false;

    TDL_AUDIO_HANDLE_T audio = NULL;
    if (tdl_audio_find(AUDIO_CODEC_NAME, &audio) != OPRT_OK) return false;
    TDL_AUDIO_INFO_T info = {0};
    if (tdl_audio_get_info(audio, &info) != OPRT_OK ||
        info.capture.format != TDL_AUDIO_FRAME_FORMAT_PCM || info.capture.sample_rate != 16000 ||
        info.capture.sample_bits != 16 || info.capture.sample_ch_num != 1) return false;
    session->pcm_playback = info.playback.format == TDL_AUDIO_FRAME_FORMAT_PCM &&
                            info.playback.sample_rate == 16000 && info.playback.sample_bits == 16 &&
                            info.playback.sample_ch_num == 1;
    capture.capacity = seconds->valueint * AUDIO_BYTES_PER_SEC;
    /* Only retain microphone data if the speaker can replay it. */
    if (session->pcm_playback) {
        capture.data = tal_malloc(capture.capacity);
        if (!capture.data) return false;
    }
    atomic_store(&capture.peak, 0U);
    atomic_store(&capture.used, 0U);
    OPERATE_RET rt = tdl_audio_open(audio, capture_pcm);
    if (rt != OPRT_OK) {
        if (capture.data) tal_free(capture.data);
        capture.data = NULL;
        PR_WARN("[FACTORY] Audio open failed: %d", rt);
        return false;
    }
    session->audio = audio;
    session->audio_played = 0;
    session->audio_length = 0;
    session->audio_peak = 0;
    session->audio_due = now_ms() + seconds->valueint * 1000U;
    atomic_store_explicit(&capture.recording, true, memory_order_release);
    return true;
}

static void finish_audio(FACTORY_SESSION_T *session, bool ok, unsigned used, unsigned peak)
{
    char result[100];
    stop_audio(session);
    snprintf(result, sizeof(result), "{\"ret\":%s,\"pcmBytes\":%u,\"peak\":%u}",
             (ok && !session->audio_fault) ? "true" : "false", used, peak);
    send_frame(session->fd, session->peer, session->peer_port, FACTORY_CMD_RECORD, result, false);
}

static void poll_audio(FACTORY_SESSION_T *session, uint32_t now)
{
    if (session->audio == NULL || (int32_t)(now - session->audio_due) < 0) return;
    if (atomic_exchange(&capture.recording, false)) {
        unsigned used = atomic_load_explicit(&capture.used, memory_order_acquire);
        unsigned peak = atomic_load(&capture.peak);
        if (used < capture.capacity * 9U / 10U || peak < AUDIO_MIN_PEAK) {
            finish_audio(session, false, used, peak);
            return;
        }
        /* A compressed speaker stream cannot accept raw microphone frames. */
        if (!session->pcm_playback) {
            finish_audio(session, true, used, peak);
            return;
        }
        /* Playback can only consume the committed prefix of the recording. */
        session->audio_length = used;
        session->audio_peak = peak;
    }
    if (session->audio_played >= session->audio_length) {
        finish_audio(session, true, session->audio_length, session->audio_peak);
        return;
    }
    size_t size = session->audio_length - session->audio_played;
    if (size > AUDIO_FRAME_BYTES) size = AUDIO_FRAME_BYTES;
    if (tdl_audio_play(session->audio, capture.data + session->audio_played, size) != OPRT_OK) {
        finish_audio(session, false, session->audio_length, session->audio_peak);
        return;
    }
    session->audio_played += size;
    if (session->audio_played < session->audio_length) session->audio_due += AUDIO_FRAME_MS;
    else session->audio_due = now_ms() + AUDIO_DRAIN_MS;
}

static OPERATE_RET read_mac(char mac[13])
{
    NW_MAC_S address;
    OPERATE_RET rt = tkl_wifi_get_mac(WF_STATION, &address);
    if (rt != OPRT_OK) return rt;
    snprintf(mac, 13, "%02x%02x%02x%02x%02x%02x",
             address.mac[0], address.mac[1], address.mac[2], address.mac[3], address.mac[4], address.mac[5]);
    return OPRT_OK;
}

static void firmware_info(char *out, size_t len)
{
    snprintf(out, len,
             "{\"ret\":\"true\",\"firmName\":\"%s\",\"firmVer\":\"%s\",\"flashSize\":%u,\"fac_pin\":\"%s\"}",
             factory_name, PROJECT_VERSION, flash_mib, TUYA_PRODUCT_ID);
}

static void factory_cli(int argc, char *argv[])
{
    char result[FACTORY_MAX_PAYLOAD];
    if (argc == 1 || (argc == 2 && strcmp(argv[1], "info") == 0)) {
        firmware_info(result, sizeof(result));
    } else if (argc == 2 && strcmp(argv[1], "mac") == 0) {
        char mac[13];
        if (read_mac(mac) != OPRT_OK) {
            tal_cli_echo("{\"ret\":false}");
            return;
        }
        snprintf(result, sizeof(result), "{\"mac\":\"%s\"}", mac);
    } else {
        tal_cli_echo("Usage: factory info | factory mac");
        return;
    }
    tal_cli_echo(result);
}

int desk_buddy_factory_register_cli(void)
{
    static const cli_cmd_t command = {
        .name = "factory",
        .help = "Desk Buddy factory information and MAC",
        .func = factory_cli,
    };
    return tal_cli_cmd_register(&command, 1);
}

static bool key_missing(const char *key)
{
    uint8_t *value = NULL;
    size_t len = 0;
    OPERATE_RET rt = tal_kv_get(key, &value, &len);
    if (value != NULL) tal_kv_free(value);
    return rt == OPRT_NOT_FOUND;
}

static OPERATE_RET scan_fixture(void)
{
    AP_IF_S *aps = NULL;
    uint32_t count = 0;
    OPERATE_RET rt = tkl_wifi_scan_ap((const int8_t *)factory_ssid, &aps, &count);
    if (rt == OPRT_OK) {
        rt = OPRT_NOT_FOUND;
        for (uint32_t i = 0; i < count; ++i) {
            if (aps[i].s_len == sizeof(factory_ssid) - 1 &&
                memcmp(aps[i].ssid, factory_ssid, sizeof(factory_ssid) - 1) == 0) {
                rt = OPRT_OK;
                break;
            }
        }
    }
    if (aps != NULL) tkl_wifi_release_ap(aps);
    return rt;
}

static void show_screen(FACTORY_SESSION_T *session, uint32_t color, const char *message)
{
    if (lv_display_get_default() == NULL) return;
    lv_vendor_disp_lock();
    if (session->screen == NULL) {
        session->screen = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(session->screen);
        lv_obj_set_size(session->screen, lv_pct(100), lv_pct(100));
        lv_obj_set_style_bg_opa(session->screen, LV_OPA_COVER, 0);
        lv_obj_remove_flag(session->screen, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        session->status = lv_label_create(session->screen);
        lv_obj_set_style_text_color(session->status, lv_color_white(), 0);
        lv_obj_set_style_text_align(session->status, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(session->status);
    }
    lv_obj_set_style_bg_color(session->screen, lv_color_hex(color), 0);
    lv_label_set_text(session->status, message);
    /* The ordinary UI task starts after the fixture disconnects. */
    lv_refr_now(lv_display_get_default());
    lv_vendor_disp_unlock();
}

static bool set_led(FACTORY_SESSION_T *session, unsigned mask)
{
    bool ok = true;
    for (unsigned i = 0; i < 2; ++i) {
        TDL_LED_HANDLE_T led = session->leds[i];
        if (!led || tdl_led_set_status(led, (mask & (1U << i)) ? TDL_LED_ON : TDL_LED_OFF) != OPRT_OK)
            ok = false;
    }
    session->flash_mask = mask;
    return ok;
}

static void poll_hardware(FACTORY_SESSION_T *session, uint32_t now)
{
    poll_audio(session, now);
    if (session->led_mode == 2 && now - session->last_blink >= LED_INTERVAL_MS) {
        set_led(session, session->flash_mask == LIGHT_1 ? LIGHT_2 : LIGHT_1);
        session->last_blink = now;
    }
    if (!session->watch_key) return;
    uint8_t pressed;
    if (tdl_encoder_read_button(session->encoder, &pressed) != OPRT_OK) return;
    if (pressed && !session->key_down &&
        !send_frame(session->fd, session->peer, session->peer_port, FACTORY_CMD_KEY, "{\"keyID\":0}", false)) return;
    session->key_down = pressed != 0;
}

static bool cmd_value(FACTORY_SESSION_T *session, const cJSON *json, char *out, size_t len)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(json, "testItem");
    const char *name = cJSON_GetStringValue(item);
    if (name == NULL) return false;

    if (strcmp(name, "pid") == 0) {
        snprintf(out, len, "{\"ret\":true,\"testItem\":\"pid\",\"type\":\"string\",\"value\":\"%s\"}",
                 TUYA_PRODUCT_ID);
        return true;
    }
    if (strcmp(name, "charger") == 0 || strcmp(name, "PowerValue") == 0 ||
        strcmp(name, "batteryMv") == 0) {
        TDL_POWER_BATTERY_STATUS_T battery = {0};
        if (tdl_power_battery_get_status(session->power, &battery) != OPRT_OK) return false;
        unsigned value = battery.voltage_mv;
        if (strcmp(name, "charger") == 0) {
            if (!battery.charger_valid) return false;
            value = battery.charger_active;
        } else if (strcmp(name, "PowerValue") == 0) {
            uint8_t percent;
            if (tdl_power_battery_get_percent(session->power, &percent) != OPRT_OK) return false;
            value = percent;
        } else if (!value) {
            return false;
        }
        snprintf(out, len, "{\"ret\":true,\"testItem\":\"%s\",\"type\":\"int\",\"value\":\"%u\"}", name, value);
        return true;
    }
    if (strcmp(name, "lcd") == 0) {
        static const uint32_t colors[] = {0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF};
        const cJSON *value = cJSON_GetObjectItemCaseSensitive(json, "value");
        if (!cJSON_IsNumber(value) || value->valuedouble != value->valueint ||
            value->valueint < 0 || value->valueint >= (int)(sizeof(colors) / sizeof(colors[0])) ||
            lv_display_get_default() == NULL) return false;
        show_screen(session, colors[value->valueint], "");
        return true;
    }
    if (strcmp(name, "encoder") == 0) {
        int32_t position;
        if (tdl_encoder_read_position(session->encoder, &position) != OPRT_OK) return false;
        snprintf(out, len, "{\"ret\":true,\"testItem\":\"encoder\",\"type\":\"int\",\"value\":\"%ld\"}",
                 (long)position);
        return true;
    }
    return false;
}

static bool run_command(FACTORY_SESSION_T *s, uint16_t cmd, uint8_t *data, size_t size, char *out, size_t len)
{
    int8_t rssi;
    switch (cmd) {
    case FACTORY_CMD_INFO:
        firmware_info(out, len);
        return true;
    case FACTORY_CMD_MAC:
        snprintf(out, len, "{\"mac\":\"%s\"}", s->mac);
        return true;
    case FACTORY_CMD_WIFI_RSSI:
        if (tkl_wifi_station_get_conn_ap_rssi(&rssi) != OPRT_OK) return false;
        snprintf(out, len, "{\"ret\":\"true\",\"rssi\":%d}", rssi);
        return true;
    case FACTORY_CMD_LED:
        if (size != 1 || data[0] > 2) return false;
        s->led_mode = data[0];
        s->last_blink = now_ms();
        return set_led(s, s->led_mode == 2 ? LIGHT_1 :
                          s->led_mode == 1 ? LIGHT_1 | LIGHT_2 : 0U);
    case FACTORY_CMD_KEY: {
        uint8_t pressed;
        if (tdl_encoder_read_button(s->encoder, &pressed) != OPRT_OK) return false;
        s->watch_key = true;
        s->key_down = pressed != 0;
        return true;
    }
    case FACTORY_CMD_RSSI:
    case FACTORY_CMD_RECORD:
    case FACTORY_CMD_VALUE:
    case FACTORY_CMD_BOOL:
        break;
    default:
        return false;
    }

    /* The legacy parser permits one trailing NUL in its JSON payload. */
    if (size != 0 && data[size - 1] == 0) --size;
    if (memchr(data, 0, size) != NULL) return false;
    data[size] = 0;
    cJSON *json = cJSON_ParseWithOpts((const char *)data, NULL, true);
    bool ok = false;
    if (cJSON_IsObject(json)) {
        if (cmd == FACTORY_CMD_RSSI) {
            const char *item = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, "item"));
            if (item != NULL && strcmp(item, "wifi") == 0) {
                ok = run_command(s, FACTORY_CMD_WIFI_RSSI, NULL, 0, out, len);
            }
        } else if (cmd == FACTORY_CMD_RECORD) {
            ok = start_audio(s, json);
        } else {
            ok = cmd_value(s, json, out, len);
        }
    }
    cJSON_Delete(json);
    return ok;
}

static void advertise(const FACTORY_SESSION_T *s)
{
    char payload[256];
    snprintf(payload, sizeof(payload),
             "{\"firmName\":\"%s\",\"firmVer\":\"%s\",\"mac\":\"%s\",\"uuid\":\"%s\","
             "\"ra\":\"\",\"msg_auth_code1\":\"\",\"flashSize\":%u,\"fac_pin\":\"%s\"}",
             factory_name, PROJECT_VERSION, s->mac, "", flash_mib, TUYA_PRODUCT_ID);
    send_frame(s->fd, UINT32_MAX, FACTORY_DISCOVERY_PORT, FACTORY_CMD_DISCOVERY, payload, false);
}

static void receive_command(FACTORY_SESSION_T *s)
{
    uint8_t frame[FACTORY_FRAME_OVERHEAD + FACTORY_MAX_PAYLOAD + 1];
    TUYA_IP_ADDR_T peer;
    uint16_t port;
    int n = tal_net_recvfrom(s->fd, frame, sizeof(frame), &peer, &port);
    uint16_t cmd;
    size_t size;
    if (n <= 0 || !parse_frame(frame, n, &cmd, &size)) return;
    if (s->active && (s->peer != peer || s->peer_port != port)) return;
    if (!s->active && cmd != FACTORY_CMD_ENTER) return;

    char result[192];
    strcpy(result, ok_json);
    bool ok = true;
    if (cmd == FACTORY_CMD_ENTER) {
        int8_t rssi;
        if (tkl_wifi_station_get_conn_ap_rssi(&rssi) == OPRT_OK) {
            snprintf(result, sizeof(result), "{\"ret\":true,\"rssi\":%d}", rssi);
        }
        s->active = true;
        s->peer = peer;
        s->peer_port = port;
        show_screen(s, 0x122333, "FACTORY TEST\nFixture connected");
        PR_NOTICE("[FACTORY] Fixture entered");
    } else if (cmd == FACTORY_CMD_EXIT) {
        const uint8_t done = 1;
        ok = tal_kv_set(completed_key, &done, sizeof(done)) == OPRT_OK;
    } else {
        ok = run_command(s, cmd, frame + 9, size, result, sizeof(result));
    }

    s->last_request = now_ms();
    const bool control = cmd == FACTORY_CMD_ENTER || cmd == FACTORY_CMD_EXIT;
    send_frame(s->fd, peer, port, cmd, ok ? result : "{\"ret\":false}", !control);
    if (cmd == FACTORY_CMD_EXIT && ok) s->completed = true;
}

static void wait_for_fixture(FACTORY_SESSION_T *session)
{
    session->last_request = now_ms();
    uint32_t last_advertisement = session->last_request - DISCOVERY_INTERVAL_MS;
    show_screen(session, 0x122333, "FACTORY TEST\nWaiting for fixture");
    PR_NOTICE("[FACTORY] Offline UDP service ready on %d", FACTORY_COMMAND_PORT);
    while (!session->completed) {
        uint32_t now = now_ms();
        if (now - session->last_request >= (session->active ? SESSION_TIMEOUT_MS : DISCOVERY_TIMEOUT_MS)) {
            PR_NOTICE("[FACTORY] Fixture timeout");
            break;
        }
        if (session->critical_mv && now - session->last_power_check >= 1000U) {
            session->last_power_check = now;
            TDL_POWER_BATTERY_STATUS_T battery = {0};
            if (tdl_power_battery_get_status(session->power, &battery) == OPRT_OK &&
                battery.supply == TDL_POWER_SUPPLY_BATTERY_LIKELY && battery.voltage_mv &&
                battery.voltage_mv <= session->critical_mv) break;
        }
        if (!session->active && now - last_advertisement >= DISCOVERY_INTERVAL_MS) {
            advertise(session);
            last_advertisement = now;
        }
        poll_hardware(session, now);
        if (session->audio_fault) break;
        receive_command(session);
        tal_system_sleep(POLL_MS);
    }
}

bool desk_buddy_factory_connect(void)
{
    if (sizeof(factory_ssid) <= 1 || sizeof(factory_ssid) > WIFI_SSID_LEN + 1U ||
        sizeof(factory_password) < 9 || sizeof(factory_password) > 64) return false;
    if (!key_missing(completed_key) || !key_missing("netinfo")) return false;
    if (tal_network_card_init() != OPRT_OK || tkl_wifi_init(NULL) != OPRT_OK ||
        scan_fixture() != OPRT_OK) return false;
    if (tkl_wifi_station_connect((const int8_t *)factory_ssid, (const int8_t *)factory_password) != OPRT_OK) {
        tkl_wifi_station_disconnect();
        return false;
    }
    return true;
}

void desk_buddy_factory_run(void)
{
    FACTORY_SESSION_T session = {.fd = -1};
    TDL_POWER_INFO_T info = {0};
    char *names[] = {BOARD_FLASH_LED_NAME, BOARD_FLASH_LED_NAME_2};
    if (read_mac(session.mac) != OPRT_OK) goto cleanup;
    session.fd = tal_net_socket_create(PROTOCOL_UDP);
    if (session.fd < 0 ||
        tal_net_bind(session.fd, 0, FACTORY_COMMAND_PORT) != 0 ||
        tal_net_set_block(session.fd, false) != OPRT_OK ||
        tal_net_set_broadcast(session.fd) != OPRT_OK ||
        tal_net_set_timeout(session.fd, 1500, TRANS_SEND) != OPRT_OK) goto cleanup;

    lv_vendor_init(DISPLAY_NAME);
    if (!lv_display_get_default()) goto cleanup;
    disp_set_backlight(lv_display_get_default(), 100U);
    session.encoder = tdl_encoder_find_dev(ENCODER_NAME);
    session.power = tdl_power_find(POWER_NAME);
    if (tdl_power_get_info(session.power, &info) == OPRT_OK)
        session.critical_mv = info.battery.v_critical_mv;
    for (unsigned i = 0; i < 2; ++i) {
        TDL_LED_HANDLE_T led = tdl_led_find_dev(names[i]);
        if (led && tdl_led_open(led) == OPRT_OK) session.leds[i] = led;
    }
    wait_for_fixture(&session);

cleanup:
    stop_audio(&session);
    set_led(&session, 0U);
    for (unsigned i = 0; i < 2; ++i) {
        if (session.leds[i]) tdl_led_close(session.leds[i]);
    }
    if (session.fd >= 0) tal_net_close(session.fd);
    if (session.screen) {
        lv_vendor_disp_lock();
        lv_obj_delete(session.screen);
        lv_vendor_disp_unlock();
    }
    if (tkl_wifi_station_disconnect() != OPRT_OK) PR_WARN("[FACTORY] Disconnect failed");
    PR_NOTICE("[FACTORY] %s, continuing regular startup", session.completed ? "Completed" : "Exited");
}
