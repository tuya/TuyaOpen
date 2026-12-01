/**
 * @file ai_agent.c
 * @brief AI agent module implementation
 *
 * This module implements the AI agent functionality, which handles communication
 * with the Tuya AI cloud service. It processes ASR, NLG, and skill data,
 * manages audio playback, and handles various AI events.
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 *
 */

#include "tuya_cloud_types.h"

#include "tal_api.h"
#include "cJSON.h"
#include "atop_service.h"
#include "tuya_ai_agent.h"
#include "tuya_ai_output.h"

#include "ai_user_event.h"
#include "ai_skill.h"

#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
#include "tdl_audio_manage.h"
#include "ai_audio_player.h"
#endif

#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
#include "ai_picture_output.h"
#endif

#if defined(ENABLE_AI_MONITOR) && (ENABLE_AI_MONITOR == 1)
#include "tuya_ai_monitor.h"
#endif
/***********************************************************
************************macro define************************
***********************************************************/

/***********************************************************
***********************typedef define***********************
***********************************************************/


/***********************************************************
***********************variable define**********************
***********************************************************/
#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
static uint16_t __s_audio_codec_type = AI_AUDIO_CODEC_MP3;

typedef struct {
    BOOL_T active;
    uint64_t start_ms;
    uint64_t first_data_ms;
    uint64_t last_data_ms;
    uint32_t packets;
    uint32_t bytes;
    uint32_t max_gap_ms;
} AI_DOWNLINK_STATS_T;

static AI_DOWNLINK_STATS_T __s_downlink_stats;

static void __downlink_stats_reset(void)
{
    memset(&__s_downlink_stats, 0, sizeof(__s_downlink_stats));
    __s_downlink_stats.start_ms = tal_system_get_millisecond();
    __s_downlink_stats.active = TRUE;
}

static void __downlink_stats_update(uint32_t len)
{
    uint64_t now_ms = tal_system_get_millisecond();

    if (!__s_downlink_stats.active) {
        __downlink_stats_reset();
    }
    if (__s_downlink_stats.packets > 0) {
        uint64_t gap_ms = now_ms - __s_downlink_stats.last_data_ms;
        if (gap_ms > __s_downlink_stats.max_gap_ms) {
            __s_downlink_stats.max_gap_ms = (uint32_t)gap_ms;
        }
    } else {
        __s_downlink_stats.first_data_ms = now_ms;
    }
    __s_downlink_stats.packets++;
    __s_downlink_stats.bytes += len;
    __s_downlink_stats.last_data_ms = now_ms;
}

static void __downlink_stats_report(void)
{
    if (!__s_downlink_stats.active) {
        return;
    }

    uint64_t now_ms = tal_system_get_millisecond();
    uint64_t first_ms = __s_downlink_stats.packets ? __s_downlink_stats.first_data_ms - __s_downlink_stats.start_ms : 0;
    uint64_t span_ms = __s_downlink_stats.packets ? __s_downlink_stats.last_data_ms - __s_downlink_stats.first_data_ms : 0;
    PR_NOTICE("[AI_DOWNLINK] codec=%u bytes=%u packets=%u first_data=%llu ms span=%llu ms max_gap=%u ms total=%llu ms",
              __s_audio_codec_type, __s_downlink_stats.bytes, __s_downlink_stats.packets,
              (unsigned long long)first_ms, (unsigned long long)span_ms,
              __s_downlink_stats.max_gap_ms, (unsigned long long)(now_ms - __s_downlink_stats.start_ms));
    __s_downlink_stats.active = FALSE;
}
#endif

#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
#define AI_AGENT_OPUS_FRAME_MS 40U
#define AI_AGENT_OPUS_BITRATE   16000U
#endif
/***********************************************************
***********************function define**********************
***********************************************************/
/**
@brief Callback function for AI agent events
@param type Event type
@param ptype Packet type
@param eid Event ID
@return OPERATE_RET Operation result
*/
OPERATE_RET __ai_agent_event_cb(AI_EVENT_TYPE type, AI_PACKET_PT ptype, AI_EVENT_ID eid)
{
    PR_DEBUG("ai agent -> recv event type: %d packet_tp:%d", type, ptype);

    if (AI_EVENT_START == type) {
        if (AI_PT_AUDIO == ptype) {
#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
            __downlink_stats_reset();
            /* Start audio player */
            ai_audio_play_tts_stream(AI_AUDIO_PLAYER_TTS_START, __s_audio_codec_type, NULL, 0);
#endif
        }
    } else if ((AI_EVENT_CHAT_BREAK == type)) {
#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
        /* Cloud break, stop audio player */
        ai_audio_player_stop(AI_AUDIO_PLAYER_FG);
#endif
        ai_user_event_notify(AI_USER_EVT_CHAT_BREAK, NULL);
    }else if(AI_EVENT_SERVER_VAD == type) {
		ai_user_event_notify(AI_USER_EVT_SERVER_VAD, NULL);
	} else if ((AI_EVENT_END == type)) {
        if (AI_PT_AUDIO == ptype) {
#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
            /* Stop audio player */
            ai_audio_play_tts_stream(AI_AUDIO_PLAYER_TTS_STOP, __s_audio_codec_type, NULL, 0);
            __downlink_stats_report();
#endif
        }
    } else if (AI_EVENT_CHAT_EXIT == type) {
        /* Stop audio player */
        ai_user_event_notify(AI_USER_EVT_EXIT, NULL);
    }

    return OPRT_OK;
}

/**
@brief Callback function for receiving media attributes
@param attr Pointer to media attribute information
@return OPERATE_RET Operation result
*/
OPERATE_RET __ai_agent_media_attr_cb(AI_BIZ_ATTR_INFO_T *attr)
{
    /* PR_DEBUG(" ai agent -> recv media attr type: %d", attr->type); */
    if (attr->type == AI_PT_AUDIO && attr->flag & AI_HAS_ATTR) {
        PR_DEBUG("ai agent -> audio codec type: %d", attr->value.audio.base.codec_type);
#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
        switch (attr->value.audio.base.codec_type) {
            case AUDIO_CODEC_MP3:
                __s_audio_codec_type = AI_AUDIO_CODEC_MP3;
                break;
            case AUDIO_CODEC_OPUS:
                __s_audio_codec_type = AI_AUDIO_CODEC_OPUS;
                break;
            default:
                __s_audio_codec_type = AI_AUDIO_CODEC_MAX;
                break;
        }
#endif
    }
    return OPRT_OK;
}

/**
@brief Callback function for receiving media data
@param type Packet type
@param data Pointer to media data
@param len Data length
@param total_len Total data length
@return OPERATE_RET Operation result
*/
OPERATE_RET __ai_agent_media_data_cb(AI_PACKET_PT type, char *data, uint32_t len, uint32_t total_len)
{
    /* TAL_PR_NOTICE(" ai agent -> recv media type %d", type); */
    OPERATE_RET rt = OPRT_OK;
    if(type == AI_PT_AUDIO) {
#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
        if (len > 0) {
            __downlink_stats_update(len);
        }
        rt = ai_audio_play_tts_stream(AI_AUDIO_PLAYER_TTS_DATA, __s_audio_codec_type, (char*)data, len);
#endif
    } else if(type == AI_PT_VIDEO) {
        /* TBD */
    } else if(type == AI_PT_IMAGE) {
        PR_DEBUG("recv image data, len:%d, total_len:%d", len, total_len);
#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
        if(len > 0) {
            rt = ai_picture_output_save_to_album((uint8_t *)data, len, total_len);
        }
#endif
    } else if(type == AI_PT_FILE) {
        /* TBD */
    }
    return rt;
}

/**
@brief Callback function for receiving text data
@param type Text type (ASR, NLG, SKILL, etc.)
@param root JSON root object containing text data
@param eof End of file flag
@return OPERATE_RET Operation result
*/
OPERATE_RET __ai_agent_text_cb(AI_TEXT_TYPE_E type, cJSON *root, BOOL_T eof)
{    
    return ai_text_process(type, root, eof);
}

/**
@brief Callback function for receiving alert notifications
@param type Alert type
@return OPERATE_RET Operation result
*/
OPERATE_RET __ai_agent_alert_cb(AI_ALERT_TYPE_E type)
{
    /* PR_DEBUG(" ai agent -> alert type: %d", type); */
    if (type == AT_PLEASE_AGAIN) {
        PR_DEBUG("ignored alert: %d", type);
        return OPRT_OK;
    }

    ai_user_event_notify(AI_USER_EVT_PLAY_ALERT, (void*)type);   

    return OPRT_OK;
}

/**
 * @brief Session initialization callback function
 *
 * This callback is called to initialize a new session.
 *
 * @param[in] data  Reserved parameter, currently unused.
 * @return int      Returns 0 on success.
 */
static int session_init_cb(void *data)
{
    (void)data;
    tuya_ai_agent_crt_session("", 0, 0, NULL, 0);
    return 0;
}

/**
@brief Initialize the AI agent module
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_agent_init(void)
{
    OPERATE_RET rt = OPRT_OK;
    AI_AGENT_CFG_T ai_agent_cfg = {0};

    memset(&ai_agent_cfg, 0x00, sizeof(AI_AGENT_CFG_T));

#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)

#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
    ai_agent_cfg.attr.audio.codec_type = AUDIO_CODEC_OPUS;
#elif defined(ENABLE_COMP_AI_AUDIO_CODEC_SPEEX) && (ENABLE_COMP_AI_AUDIO_CODEC_SPEEX == 1)
    ai_agent_cfg.attr.audio.codec_type = AUDIO_CODEC_SPEEX;
#else
    ai_agent_cfg.attr.audio.codec_type = AUDIO_CODEC_PCM;
#endif

    TDL_AUDIO_HANDLE_T audio_hdl = NULL;
    TDL_AUDIO_INFO_T audio_info = {0};
    TUYA_CALL_ERR_RETURN(tdl_audio_find(AUDIO_CODEC_NAME, &audio_hdl));
    TUYA_CALL_ERR_RETURN(tdl_audio_get_info(audio_hdl, &audio_info));

    ai_agent_cfg.attr.audio.sample_rate = audio_info.capture.sample_rate;
    ai_agent_cfg.attr.audio.channels = audio_info.capture.sample_ch_num;
    ai_agent_cfg.attr.audio.bit_depth = audio_info.capture.sample_bits;
#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
    ai_agent_cfg.attr.audio.frame_size =
        (uint16_t)(audio_info.capture.sample_rate / 1000U * AI_AGENT_OPUS_FRAME_MS);
    ai_agent_cfg.attr.audio.bitrate = AI_AGENT_OPUS_BITRATE;
    ai_agent_cfg.attr.audio.vbr = 0U;
    ai_agent_cfg.attr.audio.dtx = 0U;
    ai_agent_cfg.attr.audio.complexity = 0U;
    PR_NOTICE("audio uplink: opus %u Hz %u ch %u bps %u ms CBR; downlink: mp3",
              (unsigned int)ai_agent_cfg.attr.audio.sample_rate,
              (unsigned int)ai_agent_cfg.attr.audio.channels,
              (unsigned int)ai_agent_cfg.attr.audio.bitrate,
              (unsigned int)AI_AGENT_OPUS_FRAME_MS);
#endif

    ai_agent_cfg.codec_enable         = TRUE;
#endif

    ai_agent_cfg.output.alert_cb      = __ai_agent_alert_cb;
    ai_agent_cfg.output.text_cb       = __ai_agent_text_cb;
    ai_agent_cfg.output.media_data_cb = __ai_agent_media_data_cb;
    ai_agent_cfg.output.media_attr_cb = __ai_agent_media_attr_cb;
    ai_agent_cfg.output.event_cb      = __ai_agent_event_cb;

    TUYA_CALL_ERR_RETURN(tuya_ai_agent_init(&ai_agent_cfg));

    TUYA_CALL_ERR_LOG(tal_event_subscribe(EVENT_AI_CLIENT_RUN, "agent_session_init", session_init_cb, SUBSCRIBE_TYPE_NORMAL));

#if defined(ENABLE_AI_MONITOR) && (ENABLE_AI_MONITOR == 1)
    ai_monitor_config_t monitor_cfg = AI_MONITOR_CFG_DEFAULT;
    TUYA_CALL_ERR_RETURN(tuya_ai_monitor_init(&monitor_cfg));
#endif

    return rt;
}

/**
@brief Deinitialize the AI agent module
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_agent_deinit(void)
{
    tuya_ai_agent_deinit();

    return OPRT_OK;
}

/**
@brief Send text input to AI agent
@param content Text content to send
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_agent_send_text(char *content)
{
    OPERATE_RET rt = OPRT_OK;

    tuya_ai_input_start(true);
    TUYA_CALL_ERR_RETURN(tuya_ai_text_input((uint8_t *)content, strlen(content), strlen(content)));
    tuya_ai_input_stop();

    return rt;
}

/**
@brief Send file data to AI agent
@param data Pointer to file data
@param len File data length
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_agent_send_file(uint8_t *data, uint32_t len)
{
    OPERATE_RET rt = OPRT_OK;

    tuya_ai_input_start(true);
    TUYA_CALL_ERR_RETURN(tuya_ai_file_input((uint8_t *)data, len, len));
    tuya_ai_input_stop();

    return rt;
}

/**
@brief Send image data to AI agent
@param data Pointer to image data
@param len Image data length
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_agent_send_image(uint8_t *data, uint32_t len)
{
    OPERATE_RET rt = OPRT_OK;
    uint64_t   timestamp = tal_system_get_millisecond();

    tuya_ai_input_start(true);
    TUYA_CALL_ERR_RETURN(tuya_ai_image_input(timestamp, (uint8_t *)data, len, len));
    tuya_ai_input_stop();

    return rt;
}

/**
@brief Request cloud alert from AI agent
@param type Alert type
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_agent_cloud_alert(AI_ALERT_TYPE_E type)
{    
    char *alert_prompt = NULL;

    PR_NOTICE("ai agent -> request cloud request for %d", type);

    switch (type) {
    case AT_NETWORK_CONNECTED:
        alert_prompt = "cmd:0";
        break;
    // case AT_PLEASE_AGAIN:
    //     alert_prompt = "提示音：联网";
    //     // ty_cJSON_AddStringToObject(json, "eventType", "pleaseAgain");
    //     break;
    case AT_WAKEUP:
        alert_prompt = "cmd:1";
        break;
    case AT_LONG_KEY_TALK:
        alert_prompt = "cmd:2";
        break;
    case AT_KEY_TALK:
        alert_prompt = "cmd:3";
        break;
    case AT_WAKEUP_TALK:
        alert_prompt = "cmd:4";
        break;
    case AT_RANDOM_TALK:
        alert_prompt = "cmd:5";
        break;
    default:
        return OPRT_NOT_SUPPORTED;
    }

    return ai_agent_send_text(alert_prompt);
}

/**
@brief Switch AI agent role
@param role Role name to switch to
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_agent_role_switch(char *role)
{
    OPERATE_RET rt = OPRT_OK;
    cJSON* result = NULL;

    /* char *print_data = NULL; */
    char post_content[128] = {0};
    snprintf(post_content, sizeof(post_content), "{\"commandInfo\": \"%s\"}", role);
	
    TUYA_CALL_ERR_LOG(atop_service_comm_post_simple("thing.ai.agent.switch.role", "1.0",  post_content, NULL, &result));
    TUYA_CHECK_NULL_RETURN(result, OPRT_MID_HTTP_GET_RESP_ERROR);

    /* Free resources */
    cJSON_Delete(result);

    return OPRT_OK;    
}
