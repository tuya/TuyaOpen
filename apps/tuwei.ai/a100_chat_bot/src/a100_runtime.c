/**
 * @file a100_runtime.c
 * @brief A100 mode, session and audio routing.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
#include "tal_api.h"
#include "cJSON.h"
#include "tuya_ai_agent.h"
#include "tuya_ai_output.h"
#include "ai_chat_main.h"
#include "ai_skill.h"
#include "ai_mode_a100.h"
#if !ENABLE_COMP_AI_AUDIO_CODEC_PCM
#error "A100 capture requires PCM input"
#endif
#include <string.h>

extern OPERATE_RET          a100_display_start(void);
static AI_USER_EVENT_NOTIFY app_notify;
static THREAD_HANDLE        mode_thread;
static uint16_t             codec = AI_AUDIO_CODEC_MP3;

static void dispatch(AI_NOTIFY_EVENT_T *event)
{
    ai_mode_handle_event(event);
    switch (event->type) {
    case AI_USER_EVT_PLAY_ALERT:
        ai_audio_player_alert((AI_AUDIO_ALERT_TYPE_E)(uintptr_t)event->data);
        break;
    case AI_USER_EVT_PLAY_CTL_RESUME:
    case AI_USER_EVT_PLAY_CTL_PLAY:
        ai_audio_player_set_resume(true);
        break;
    case AI_USER_EVT_PLAY_CTL_PAUSE:
        ai_audio_player_stop(AI_AUDIO_PLAYER_BG);
        break;
    case AI_USER_EVT_PLAY_CTL_REPLAY:
        ai_audio_player_set_replay(true);
        break;
    default:
        break;
    }
    if (app_notify)
        app_notify(event);
}

static OPERATE_RET cloud_event(AI_EVENT_TYPE event, AI_PACKET_PT type, AI_EVENT_ID id)
{
    if (event == AI_EVENT_CHAT_EXIT)
        ai_user_event_notify(AI_USER_EVT_EXIT, NULL);
    if (!a100_voice_accept_reply())
        return OPRT_OK;
    if (type == AI_PT_AUDIO && (event == AI_EVENT_START || event == AI_EVENT_END)) {
        return ai_audio_play_tts_stream(event == AI_EVENT_START ? AI_AUDIO_PLAYER_TTS_START : AI_AUDIO_PLAYER_TTS_STOP,
                                        codec, NULL, 0);
    }
    if (event == AI_EVENT_CHAT_BREAK) {
        ai_audio_player_stop(AI_AUDIO_PLAYER_FG);
        ai_user_event_notify(AI_USER_EVT_CHAT_BREAK, NULL);
    }
    return OPRT_OK;
}

static OPERATE_RET media(AI_PACKET_PT type, char *data, uint32_t len, uint32_t total)
{
    if (type != AI_PT_AUDIO || !a100_voice_accept_reply())
        return OPRT_OK;
    return ai_audio_play_tts_stream(AI_AUDIO_PLAYER_TTS_DATA, codec, data, len);
}

static OPERATE_RET attributes(AI_BIZ_ATTR_INFO_T *attr)
{
    if (attr->type == AI_PT_AUDIO && (attr->flag & AI_HAS_ATTR)) {
        codec = attr->value.audio.base.codec_type == AUDIO_CODEC_OPUS ? AI_AUDIO_CODEC_OPUS : AI_AUDIO_CODEC_MP3;
    }
    return OPRT_OK;
}

static OPERATE_RET text_reply(AI_TEXT_TYPE_E type, cJSON *root, BOOL_T eof)
{
    if ((type == AI_TEXT_ASR || type == AI_TEXT_NLG) && !a100_voice_accept_reply())
        return OPRT_OK;
    return ai_text_process(type, root, eof);
}

static OPERATE_RET alert(AI_ALERT_TYPE_E type)
{
    if (type != AT_PLEASE_AGAIN && a100_voice_accept_reply())
        ai_user_event_notify(AI_USER_EVT_PLAY_ALERT, (void *)(uintptr_t)type);
    return OPRT_OK;
}

static int new_session(void *data)
{
    tuya_ai_agent_crt_session("", 0, 0, NULL, 0);
    return OPRT_OK;
}

static int online(void *data)
{
    static bool started;
    if (started)
        return OPRT_OK;
    AI_AGENT_CFG_T cfg         = {0};
    cfg.attr.audio.codec_type  = AUDIO_CODEC_PCM;
    cfg.attr.audio.sample_rate = 16000;
    cfg.attr.audio.channels    = 1;
    cfg.attr.audio.bit_depth   = 16;
    cfg.output.event_cb        = cloud_event;
    cfg.output.media_data_cb   = media;
    cfg.output.media_attr_cb   = attributes;
    cfg.output.text_cb         = text_reply;
    cfg.output.alert_cb        = alert;
    OPERATE_RET rt             = tuya_ai_agent_init(&cfg);
    started                    = rt == OPRT_OK;
    return rt;
}

static void mode_loop(void *arg)
{
    for (;;) {
        ai_mode_task_running(arg);
        a100_capture_poll();
        tal_system_sleep(20);
    }
}

OPERATE_RET a100_runtime_init(AI_USER_EVENT_NOTIFY notify)
{
    OPERATE_RET rt      = OPRT_OK;
    app_notify          = notify;
    THREAD_CFG_T thread = {.priority = THREAD_PRIO_5, .stackDepth = 6144, .thrdname = "a100_mode"};
    TUYA_CALL_ERR_RETURN(a100_voice_register());
    AI_CHAT_MODE_E mode   = AI_CHAT_MODE_WAKEUP;
    int            volume = 70;
    uint8_t       *value  = NULL;
    size_t         length = 0;
    if (tal_kv_get("ty_ai_chat_par", &value, &length) == OPRT_OK) {
        cJSON *settings = cJSON_ParseWithLength((const char *)value, length);
        tal_kv_free(value);
        cJSON *saved = cJSON_GetObjectItem(settings, "volume");
        if (cJSON_IsNumber(saved) && saved->valueint >= 0 && saved->valueint <= 100)
            volume = saved->valueint;
        saved = cJSON_GetObjectItem(settings, "chat_mode");
        if (cJSON_IsNumber(saved) && saved->valueint == AI_CHAT_MODE_FREE)
            mode = AI_CHAT_MODE_FREE;
        cJSON_Delete(settings);
    }
    TUYA_CALL_ERR_RETURN(ai_mode_init(mode));
    ai_user_event_notify_register(dispatch);
    TUYA_CALL_ERR_RETURN(a100_display_start());
    TUYA_CALL_ERR_RETURN(a100_capture_init());
    TUYA_CALL_ERR_RETURN(ai_audio_player_init());
    TUYA_CALL_ERR_RETURN(ai_audio_player_set_vol(volume));
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_AI_CLIENT_RUN, "a100_session", new_session, SUBSCRIBE_TYPE_NORMAL));
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_MQTT_CONNECTED, "a100_online", online, SUBSCRIBE_TYPE_EMERGENCY));
    return tal_thread_create_and_start(&mode_thread, NULL, NULL, mode_loop, NULL, &thread);
}
