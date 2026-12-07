/**
 * @file desk_buddy_chat.c
 * @brief Desk Buddy application-owned chat entry.
 *
 * This file wires the generic AI components together for the Desk Buddy
 * interaction model. It deliberately does not use ai_chat_main.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"
#include "tkl_memory.h"
#include "cJSON.h"

#include "ai_agent.h"
#include "tuya_ai_agent.h"
#include "ai_audio_input.h"
#include "ai_audio_player.h"
#include "ai_manage_mode.h"
#include "ai_mcp.h"
#include "ai_picture.h"
#include "ai_user_event.h"

#include "desk_buddy_chat.h"
#include "desk_buddy_mode.h"
#include "desk_buddy_ui.h"

#define DESK_BUDDY_CHAT_KV          "ty_ai_chat_par"
#define DESK_BUDDY_DEFAULT_VOLUME   70
#define DESK_BUDDY_HEAP_LOG_MS      (10U * 1000U)
#define DESK_BUDDY_AUDIO_SLICE_MS   80U
#define DESK_BUDDY_VAD_ACTIVE_MS    200U
#define DESK_BUDDY_VAD_OFF_MS       1000U

static THREAD_HANDLE sg_mode_thread;
static TIMER_ID      sg_heap_timer;
static bool          sg_agent_ready;

static int __chat_load_volume(void)
{
    uint8_t *value = NULL;
    size_t   len = 0;
    int      volume = DESK_BUDDY_DEFAULT_VOLUME;

    if (tal_kv_get(DESK_BUDDY_CHAT_KV, &value, &len) != OPRT_OK || value == NULL) {
        return volume;
    }

    cJSON *root = cJSON_Parse((const char *)value);
    tal_kv_free(value);
    if (root == NULL) {
        return volume;
    }

    cJSON *item = cJSON_GetObjectItem(root, "volume");
    if (cJSON_IsNumber(item) && item->valueint >= 0 && item->valueint <= 100) {
        volume = item->valueint;
    }
    cJSON_Delete(root);
    return volume;
}

static void __chat_save_volume(int volume)
{
    char buf[32];

    snprintf(buf, sizeof(buf), "{\"volume\":%d}", volume);
    if (tal_kv_set(DESK_BUDDY_CHAT_KV, (const uint8_t *)buf, strlen(buf)) != OPRT_OK) {
        PR_WARN("[CHAT] volume persistence failed");
    }
}

static int __chat_audio_output(uint8_t *data, uint16_t datalen)
{
    OPERATE_RET rt = OPRT_OK;
#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
    uint64_t timestamp;

    if (!sg_agent_ready) {
        return OPRT_OK;
    }

#if defined(ENABLE_AUDIO_AEC) && (ENABLE_AUDIO_AEC == 1)
    timestamp = tal_system_get_millisecond();
    TUYA_CALL_ERR_LOG(tuya_ai_audio_input(timestamp, timestamp, data, datalen, datalen));
#else
    if (!ai_audio_player_is_playing()) {
        timestamp = tal_system_get_millisecond();
        TUYA_CALL_ERR_LOG(tuya_ai_audio_input(timestamp, timestamp, data, datalen, datalen));
    }
#endif
#else
    (void)data;
    (void)datalen;
#endif
    return OPRT_OK;
}

static int __chat_vad_change(void *data)
{
#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
    AI_AUDIO_VAD_STATE_E state;

    if (data == NULL) {
        return OPRT_INVALID_PARM;
    }
    state = (AI_AUDIO_VAD_STATE_E)data;
    return ai_mode_vad_change(state);
#else
    (void)data;
    return OPRT_OK;
#endif
}

static int __chat_mqtt_connected(void *data)
{
    OPERATE_RET rt;
    int volume;

    (void)data;
    TUYA_CALL_ERR_RETURN(ai_agent_init());

    volume = __chat_load_volume();
    TUYA_CALL_ERR_RETURN(desk_buddy_chat_set_volume(volume));
    TUYA_CALL_ERR_RETURN(ai_mode_init(DESK_BUDDY_CHAT_MODE));
    sg_agent_ready = true;
    return OPRT_OK;
}

static void __chat_dispatch_event(AI_NOTIFY_EVENT_T *event)
{
    if (event == NULL) {
        return;
    }

    (void)ai_mode_handle_event(event);

#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
    switch (event->type) {
    case AI_USER_EVT_PLAY_CTL_PLAY:
    case AI_USER_EVT_PLAY_CTL_RESUME:
        ai_audio_player_set_resume(true);
        break;
    case AI_USER_EVT_PLAY_CTL_PAUSE:
        ai_audio_player_stop(AI_AUDIO_PLAYER_BG);
        break;
    case AI_USER_EVT_PLAY_CTL_REPLAY:
        ai_audio_player_set_replay(true);
        break;
    case AI_USER_EVT_PLAY_ALERT:
        ai_audio_player_alert((AI_AUDIO_ALERT_TYPE_E)event->data);
        break;
    default:
        break;
    }
#endif

    desk_buddy_ui_chat_event(event);
}

static void __chat_mode_thread(void *arg)
{
    (void)arg;
    while (tal_thread_get_state(sg_mode_thread) == THREAD_STATE_RUNNING) {
        (void)ai_mode_task_running(NULL);
        tal_system_sleep(20U);
    }
}

static void __chat_heap_log_cb(TIMER_ID timer_id, void *arg)
{
    (void)timer_id;
    (void)arg;
#if defined(ENABLE_PSRAM) && (ENABLE_PSRAM == 1)
    PR_INFO("Free heap size:%u, Free psram heap size:%d",
            (unsigned)tal_system_get_free_heap_size(),
            tkl_system_psram_get_free_heap_size());
#else
    PR_INFO("Free heap size:%u", (unsigned)tal_system_get_free_heap_size());
#endif
}

#if defined(ENABLE_IMAGE_ALBUM) && (ENABLE_IMAGE_ALBUM == 1) && \
    defined(ENABLE_PSRAM) && (ENABLE_PSRAM == 1)
static OPERATE_RET __chat_register_image_album_memory(void)
{
    const IMAGE_ALBUM_MEM_OPS_T ops = {
        .alloc = tkl_system_psram_malloc,
        .free  = tkl_system_psram_free,
        .copy  = tkl_system_psram_memcpy,
    };

    return image_album_mem_ops_register(&ops);
}
#endif

OPERATE_RET desk_buddy_chat_init(void)
{
    OPERATE_RET rt;
    int volume;

    TUYA_CALL_ERR_RETURN(desk_buddy_mode_register());
    ai_user_event_notify_register(__chat_dispatch_event);

    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_MQTT_CONNECTED, "desk_buddy_chat",
                                             __chat_mqtt_connected, SUBSCRIBE_TYPE_EMERGENCY));
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_AI_CLIENT_RUN, "desk_buddy_mode",
                                             ai_mode_client_run, SUBSCRIBE_TYPE_NORMAL));

#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
    AI_AUDIO_INPUT_CFG_T input_cfg = {
        .vad_mode = AI_AUDIO_VAD_MANUAL,
        .vad_off_ms = DESK_BUDDY_VAD_OFF_MS,
        .vad_active_ms = DESK_BUDDY_VAD_ACTIVE_MS,
        .slice_ms = DESK_BUDDY_AUDIO_SLICE_MS,
        .output_cb = __chat_audio_output,
    };
    TUYA_CALL_ERR_RETURN(ai_audio_input_init(&input_cfg));
    TUYA_CALL_ERR_RETURN(ai_audio_player_init());
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_AUDIO_VAD, "desk_buddy_vad",
                                             __chat_vad_change, SUBSCRIBE_TYPE_NORMAL));
    volume = __chat_load_volume();
    TUYA_CALL_ERR_RETURN(desk_buddy_chat_set_volume(volume));
#else
    volume = DESK_BUDDY_DEFAULT_VOLUME;
    (void)volume;
#endif

#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
#if defined(ENABLE_IMAGE_ALBUM) && (ENABLE_IMAGE_ALBUM == 1) && \
    defined(ENABLE_PSRAM) && (ENABLE_PSRAM == 1)
    TUYA_CALL_ERR_RETURN(__chat_register_image_album_memory());
#endif
    TUYA_CALL_ERR_RETURN(ai_picture_init());
#endif
#if defined(ENABLE_COMP_AI_MCP) && (ENABLE_COMP_AI_MCP == 1)
    TUYA_CALL_ERR_RETURN(ai_mcp_init());
#endif

    THREAD_CFG_T thread_cfg = {
        .stackDepth = 3U * 1024U,
        .priority = THREAD_PRIO_5,
        .thrdname = "desk_buddy_mode",
        .psram_mode = 1,
    };
    rt = tal_thread_create_and_start(&sg_mode_thread, NULL, NULL,
                                     __chat_mode_thread, NULL, &thread_cfg);
    if (rt != OPRT_OK) {
        return rt;
    }

    tal_sw_timer_create(__chat_heap_log_cb, NULL, &sg_heap_timer);
    tal_sw_timer_start(sg_heap_timer, DESK_BUDDY_HEAP_LOG_MS, TAL_TIMER_CYCLE);
    return OPRT_OK;
}

OPERATE_RET desk_buddy_chat_set_volume(int volume)
{
    OPERATE_RET rt;

    if (volume < 0 || volume > 100) {
        return OPRT_INVALID_PARM;
    }

#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
    rt = ai_audio_player_set_vol(volume);
    if (rt != OPRT_OK) {
        return rt;
    }
#endif
    __chat_save_volume(volume);
    return OPRT_OK;
}

int desk_buddy_chat_get_volume(void)
{
    int volume = DESK_BUDDY_DEFAULT_VOLUME;

#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
    if (ai_audio_player_get_vol(&volume) != OPRT_OK) {
        volume = DESK_BUDDY_DEFAULT_VOLUME;
    }
#endif
    return volume;
}
