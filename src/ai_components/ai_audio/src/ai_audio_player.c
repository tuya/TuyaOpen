/**
 * @file ai_audio_player.c
 * @brief This file contains the implementation of the audio player module, which is responsible for playing audio
 * streams.
 *
 * @version 0.1
 * @date 2025-03-25
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 *
 */
#define MINIMP3_IMPLEMENTATION

#include "tal_api.h"
#include "tuya_ringbuf.h"
#include "svc_ai_player.h"

#include "media_src.h"
#include "ai_user_event.h"
#include "ai_agent.h"
#include "ai_audio_player.h"
/***********************************************************
************************macro define************************
***********************************************************/
// Music digital-gain levels used to duck background music while TTS is playing.
// These are absolute digital scale values (0~PLAYER_MAX_VOLUME), independent
// from the user-facing hardware volume.
#define AI_AUDIO_MUSIC_DIGITAL_GAIN_NORMAL  100
#define AI_AUDIO_MUSIC_DIGITAL_GAIN_DUCK    50

/***********************************************************
***********************typedef define***********************
***********************************************************/

/***********************************************************
********************function declaration********************
***********************************************************/

/***********************************************************
***********************variable define**********************
***********************************************************/
static bool __s_music_continuous = false;
static bool __s_music_replay = false;
static bool __s_tts_play_flag = false;
static bool __s_tts_passthrough = false;
static bool __s_tone_passthrough = false;
static AI_PLAYER_HANDLE __s_tone_player = NULL;
static AI_PLAYLIST_HANDLE __s_tone_playlist = NULL;
static AI_PLAYER_HANDLE __s_music_player = NULL;
static AI_PLAYLIST_HANDLE __s_music_playlist = NULL;
static AI_PLAYER_ALERT_CUSTOM_CB __s_alert_custom_cb = NULL;

typedef struct {
    BOOL_T active;
    uint64_t host_start_ms;
    uint64_t first_play_ms;
    uint32_t packets;
    uint32_t bytes;
    uint32_t max_feed_ms;
    uint32_t slow_feeds;
} TTS_FEED_STATS_T;

static TTS_FEED_STATS_T __s_tts_feed_stats;
/***********************************************************
***********************function define**********************
***********************************************************/
static bool __audio_can_passthrough(AI_AUDIO_CODEC_E codec)
{
    AI_PLAYER_CONSUMER_CAPS_T caps;

    if (codec >= AI_AUDIO_CODEC_MAX ||
        tuya_ai_player_get_consumer_caps(&caps) != OPRT_OK) {
        return false;
    }
    return (caps.passthrough_codec_mask & AI_PLAYER_CODEC_MASK(codec)) != 0U;
}

#if defined(AI_PLAYER_ALERT_SOURCE_LOCAL) && (AI_PLAYER_ALERT_SOURCE_LOCAL == 1)

OPERATE_RET __player_local_alert(AI_AUDIO_ALERT_TYPE_E type)
{
    OPERATE_RET rt = OPRT_OK;
    uint8_t *audio_data = NULL;
    uint32_t audio_size = 0;

    switch(type) {
    case AI_AUDIO_ALERT_POWER_ON:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_POWER_ON;
        audio_size = sizeof(LOCAL_ALERT_SRC_POWER_ON);
    break;
    case AI_AUDIO_ALERT_NOT_ACTIVE:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_NOT_ACTIVE;
        audio_size = sizeof(LOCAL_ALERT_SRC_NOT_ACTIVE);
    break;
    case AI_AUDIO_ALERT_NETWORK_CFG:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_NET_CFG;
        audio_size = sizeof(LOCAL_ALERT_SRC_NET_CFG);
    break;
    case AI_AUDIO_ALERT_NETWORK_FAIL:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_NET_FAILED;
        audio_size = sizeof(LOCAL_ALERT_SRC_NET_FAILED);
    break;
    case AI_AUDIO_ALERT_NETWORK_DISCONNECT:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_NET_DISCONNECT;
        audio_size = sizeof(LOCAL_ALERT_SRC_NET_DISCONNECT);
    break;
    case AI_AUDIO_ALERT_NETWORK_CONNECTED:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_NET_CONNECTED;
        audio_size = sizeof(LOCAL_ALERT_SRC_NET_CONNECTED);
    break;
    case AI_AUDIO_ALERT_BATTERY_LOW:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_LOW_BATTERY;
        audio_size = sizeof(LOCAL_ALERT_SRC_LOW_BATTERY);
    break;
    case AI_AUDIO_ALERT_PLEASE_AGAIN:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_PLEASE_AGAIN;
        audio_size = sizeof(LOCAL_ALERT_SRC_PLEASE_AGAIN);
    break;
    case AI_AUDIO_ALERT_LONG_KEY_TALK:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_LONG_KEY_TALK;
        audio_size = sizeof(LOCAL_ALERT_SRC_LONG_KEY_TALK);
    break;
    case AI_AUDIO_ALERT_KEY_TALK:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_KEY_TALK;
        audio_size = sizeof(LOCAL_ALERT_SRC_KEY_TALK);
    break;
    case AI_AUDIO_ALERT_WAKEUP_TALK:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_WAKEUP_TALK;
        audio_size = sizeof(LOCAL_ALERT_SRC_WAKEUP_TALK);
    break;
    case AI_AUDIO_ALERT_RANDOM_TALK:
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_FREE_TALK;
        audio_size = sizeof(LOCAL_ALERT_SRC_FREE_TALK);
    break;
    case AI_AUDIO_ALERT_WAKEUP: 
        audio_data = (uint8_t*)LOCAL_ALERT_SRC_WAKEUP;
        audio_size = sizeof(LOCAL_ALERT_SRC_WAKEUP);
    break;
    default:
        PR_NOTICE("audio player -> local alert type: %d not support", type);
        break;
    }

    if(audio_data && audio_size) {
        TUYA_CALL_ERR_LOG(ai_audio_play_data(AI_AUDIO_CODEC_MP3, audio_data, audio_size));
    }

    return rt;
}

#endif

#if defined(AI_AGENT_ENABLE_CLOUD_ALERT) && (AI_AGENT_ENABLE_CLOUD_ALERT == 1)
OPERATE_RET __player_cloud_alert(AI_AUDIO_ALERT_TYPE_E type)
{
    OPERATE_RET rt = OPRT_OK;

    rt = ai_agent_cloud_alert(type);
    if(rt != OPRT_OK) {
        TUYA_CALL_ERR_LOG(ai_audio_play_data(AI_AUDIO_CODEC_MP3, \
                        (uint8_t*)media_src_dingdong, \
                        sizeof(media_src_dingdong)));
    }

    return rt;
}

#endif


/**
@brief Player event callback function
@param data Pointer to player event data
@return OPERATE_RET Operation result
*/
static OPERATE_RET __player_event(void *data)
{
    TUYA_CHECK_NULL_RETURN(data, OPRT_OK);

    AI_PLAYER_EVT_T *event = (AI_PLAYER_EVT_T*)data;
    PR_DEBUG("audio player -> player %s event: %d", (event->handle == __s_tone_player) ? "tts" : "music", event->state);

    OPERATE_RET rt = OPRT_OK;

    /* Player finished or failed */
    if (event->state == AI_PLAYER_STOPPED) {
        PR_DEBUG("audio player -> stop event");
        if (event->handle == __s_tone_player && __s_tts_feed_stats.active) {
            uint64_t now_ms = tal_system_get_millisecond();
            uint64_t playback_ms = __s_tts_feed_stats.first_play_ms ? now_ms - __s_tts_feed_stats.first_play_ms : 0;
            PR_NOTICE("[AI_DOWNLINK] feeder bytes=%u packets=%u host_span=%llu ms playback=%llu ms max_feed=%u ms slow_feeds=%u",
                      __s_tts_feed_stats.bytes, __s_tts_feed_stats.packets,
                      (unsigned long long)(now_ms - __s_tts_feed_stats.host_start_ms),
                      (unsigned long long)playback_ms, __s_tts_feed_stats.max_feed_ms,
                      __s_tts_feed_stats.slow_feeds);
            __s_tts_feed_stats.active = FALSE;
        }
        if (!ai_audio_player_is_playing()) {
            ai_user_event_notify(AI_USER_EVT_PLAY_END, NULL);
        } else if (event->handle == __s_tone_player) {
            /* TTS finished while music is still playing: restore music digital gain */
            PR_DEBUG("audio player -> tts stop, restore music digital gain to %d",
                     AI_AUDIO_MUSIC_DIGITAL_GAIN_NORMAL);
            tuya_ai_player_set_volume(__s_music_player, AI_AUDIO_MUSIC_DIGITAL_GAIN_NORMAL);
        }

        /* If TTS play stop, reset play flag */
        if(event->handle == __s_tone_player && __s_tts_play_flag) {
            __s_tts_play_flag = FALSE;
        }
        if (event->handle == __s_tone_player && __s_tts_passthrough) {
            TUYA_CALL_ERR_LOG(tuya_ai_player_set_decoder_mode(true));
            __s_tts_passthrough = false;
        }
        if (event->handle == __s_tone_player && __s_tone_passthrough) {
            TUYA_CALL_ERR_LOG(tuya_ai_player_set_decoder_mode(true));
            __s_tone_passthrough = false;
        }
    }
    else if (event->state == AI_PLAYER_PLAYING) {
        PR_DEBUG("audio player -> playing start event");
        if (event->handle == __s_tone_player && __s_tts_feed_stats.active && __s_tts_feed_stats.first_play_ms == 0) {
            __s_tts_feed_stats.first_play_ms = tal_system_get_millisecond();
        }
        if (event->handle == __s_tone_player && AI_PLAYER_PLAYING == tuya_ai_player_get_state(__s_music_player)) {
            /* TTS started while music is playing: duck music digital gain */
            PR_DEBUG("audio player -> tts start, duck music digital gain to %d",
                     AI_AUDIO_MUSIC_DIGITAL_GAIN_DUCK);
            tuya_ai_player_set_volume(__s_music_player, AI_AUDIO_MUSIC_DIGITAL_GAIN_DUCK);
        }
        ai_user_event_notify(AI_USER_EVT_PLAY_CTL_PLAY, NULL);
    } else if (event->state == AI_PLAYER_PAUSED) {
        PR_DEBUG("audio player -> pause event");
        ai_user_event_notify(AI_USER_EVT_PLAY_CTL_PAUSE, NULL);
    }

    return rt;
}

/**
@brief Initialize the audio player module
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_player_init(void)
{
    OPERATE_RET rt = OPRT_OK;
    
    /* Player init */
    AI_PLAYER_CFG_T cfg = {.sample = 16000, .datebits = 16, .channel = 1};
    TUYA_CALL_ERR_GOTO(tuya_ai_player_service_init(&cfg), __error);

    /* TTS player */
    TUYA_CALL_ERR_GOTO(tuya_ai_player_create(AI_PLAYER_MODE_FOREGROUND, &__s_tone_player), __error);

    AI_PLAYLIST_CFG_T ton_cfg = {.auto_play = true,.capacity = 2};
    TUYA_CALL_ERR_GOTO(tuya_ai_playlist_create(__s_tone_player, &ton_cfg, &__s_tone_playlist), __error);

    /* Music player */
    TUYA_CALL_ERR_GOTO(tuya_ai_player_create(AI_PLAYER_MODE_BACKGROUND, &__s_music_player), __error);

    AI_PLAYLIST_CFG_T misc_cfg = {.auto_play = true,.capacity = 32};
    TUYA_CALL_ERR_GOTO(tuya_ai_playlist_create(__s_music_player, &misc_cfg, &__s_music_playlist), __error);

    /* Player state */
    TUYA_CALL_ERR_GOTO(tal_event_subscribe(EVENT_AI_PLAYER_STATE, "ai_player", __player_event, SUBSCRIBE_TYPE_NORMAL), __error);

    return rt;

__error:
    ai_audio_player_deinit();

    return rt;
}

/**
@brief Deinitialize the audio player module
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_player_deinit(void)
{
    OPERATE_RET rt = OPRT_OK;

    if (__s_tone_player) {
        TUYA_CALL_ERR_LOG(tuya_ai_player_destroy(__s_tone_player));
        __s_tone_player = NULL;
    }
    
    if (__s_tone_playlist) {
        TUYA_CALL_ERR_LOG(tuya_ai_playlist_destroy(__s_tone_playlist));
        __s_tone_playlist = NULL;
    }

    if (__s_music_player) {
        TUYA_CALL_ERR_LOG(tuya_ai_player_destroy(__s_music_player));
        __s_music_player = NULL;
    }
    
    if (__s_music_playlist) {
        TUYA_CALL_ERR_LOG(tuya_ai_playlist_destroy(__s_music_playlist));
        __s_music_playlist = NULL;
    }

    /* Player deinit */
    TUYA_CALL_ERR_RETURN(tuya_ai_player_service_deinit());
    
    return rt;
}

/**
@brief Set music continuous play flag
@param is_music_continuous Continuous play flag
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_player_set_resume(bool is_music_continuous)
{
    __s_music_continuous = is_music_continuous;
    return OPRT_OK;
}

/**
@brief Set music replay flag
@param is_music_replay Replay flag
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_player_set_replay(bool is_music_replay)
{
    __s_music_replay = is_music_replay;
    return OPRT_OK;
}

/**
@brief Check if audio player is currently playing
@return uint8_t Returns TRUE if playing, FALSE otherwise
*/
uint8_t ai_audio_player_is_playing(void)
{
    if (tuya_ai_player_get_state(__s_tone_player) == AI_PLAYER_PLAYING ||
        tuya_ai_player_get_state(__s_music_player) == AI_PLAYER_PLAYING) {
            return TRUE;
    } 

    return FALSE;
}

/**
@brief Play music from playlist
@param music Pointer to music structure containing playlist
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_play_music(AI_AUDIO_MUSIC_T *music)
{
    OPERATE_RET rt = OPRT_OK;
    if (music->src_cnt <= 0) {
        PR_ERR("music src cnt is 0");
        return rt;
    }

    TUYA_CALL_ERR_LOG(tuya_ai_playlist_clear(__s_music_playlist));
    for (int i = 0; i < music->src_cnt; i++) {

        PR_DEBUG("audio player -> player music url %s", music->src_array[i].url);
        TUYA_CALL_ERR_LOG(tuya_ai_playlist_add(__s_music_playlist, AI_PLAYER_SRC_URL,\
                                               music->src_array[i].url, music->src_array[i].format));
    }

    return rt;
}

/**
@brief Play TTS from URL
@param playtts Pointer to TTS play structure
@param is_loop Loop flag (unused)
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_play_tts_url(AI_AUDIO_PLAY_TTS_T *playtts, bool is_loop)
{
    OPERATE_RET rt = OPRT_OK;

    TUYA_CHECK_NULL_RETURN(playtts, OPRT_INVALID_PARM);
    TUYA_CHECK_NULL_RETURN(playtts->tts.url, OPRT_INVALID_PARM);

    PR_DEBUG("audio player -> player tts url %s", playtts->tts.url);
    TUYA_CALL_ERR_LOG(tuya_ai_playlist_clear(__s_tone_playlist));
    TUYA_CALL_ERR_LOG(tuya_ai_playlist_add(__s_tone_playlist, AI_PLAYER_SRC_URL, \
                                           playtts->tts.url, playtts->tts.format));

    return rt;
}

/**
@brief Play audio data from memory
@param format Audio codec format
@param data Pointer to audio data
@param len Audio data length
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_play_data(AI_AUDIO_CODEC_E format, uint8_t *data, uint32_t len)
{
    OPERATE_RET rt = OPRT_OK;

    TUYA_CALL_ERR_LOG(tuya_ai_playlist_stop(__s_tone_playlist));

    if (data && len > 0) {
        PR_NOTICE("audio player -> player tts mem data len %d", len);
        __s_tone_passthrough = __audio_can_passthrough(format);
        TUYA_CALL_ERR_LOG(tuya_ai_player_set_decoder_mode(!__s_tone_passthrough));
        if (__s_tone_passthrough) {
            PR_NOTICE("audio player -> alert passthrough format=%u", format);
        }
        TUYA_CALL_ERR_LOG(tuya_ai_player_start(__s_tone_player, AI_PLAYER_SRC_MEM, NULL, format));
        TUYA_CALL_ERR_LOG(tuya_ai_player_feed(__s_tone_player, (uint8_t *)data, len));
        TUYA_CALL_ERR_LOG(tuya_ai_player_feed(__s_tone_player, NULL, 0));
    } 

    return rt;
}

/**
@brief Play TTS stream data
@param state TTS stream state (START, DATA, STOP, ABORT)
@param codec Audio codec format
@param data Pointer to TTS data
@param len TTS data length
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_play_tts_stream(AI_AUDIO_PLAYER_TTS_STATE_E state, AI_AUDIO_CODEC_E codec, char *data,  int len)
{
    OPERATE_RET rt = OPRT_OK;
    
    switch(state) {
    case AI_AUDIO_PLAYER_TTS_START:
        PR_DEBUG("audio player -> tts stream start");
        memset(&__s_tts_feed_stats, 0, sizeof(__s_tts_feed_stats));
        __s_tts_feed_stats.active = TRUE;
        __s_tts_feed_stats.host_start_ms = tal_system_get_millisecond();
        __s_tts_play_flag = TRUE;
        __s_tts_passthrough = __audio_can_passthrough(codec);
        ai_user_event_notify(AI_USER_EVT_TTS_PRE, NULL);
        TUYA_CALL_ERR_LOG(tuya_ai_player_set_decoder_mode(!__s_tts_passthrough));
        if (__s_tts_passthrough) {
            PR_NOTICE("audio player -> encoded passthrough format=%u", codec);
        }
        TUYA_CALL_ERR_LOG(tuya_ai_playlist_clear(__s_tone_playlist));
        TUYA_CALL_ERR_LOG(tuya_ai_player_start(__s_tone_player, AI_PLAYER_SRC_MEM, NULL, codec));
        ai_user_event_notify(AI_USER_EVT_TTS_START, NULL);
        break;
    case AI_AUDIO_PLAYER_TTS_DATA:
        // PR_DEBUG("audio player -> tts stream data %d", len);        
        if (data && len > 0 && __s_tts_play_flag) {
            uint64_t feed_start_ms = tal_system_get_millisecond();
            OPERATE_RET feed_rt = tuya_ai_player_feed(__s_tone_player, (uint8_t *)data, len);
            uint64_t feed_ms = tal_system_get_millisecond() - feed_start_ms;
            if (feed_ms > __s_tts_feed_stats.max_feed_ms) {
                __s_tts_feed_stats.max_feed_ms = (uint32_t)feed_ms;
            }
            if (feed_ms >= 100) {
                __s_tts_feed_stats.slow_feeds++;
            }
            __s_tts_feed_stats.packets++;
            __s_tts_feed_stats.bytes += (uint32_t)len;
            TUYA_CALL_ERR_LOG(feed_rt);
        }
        ai_user_event_notify(AI_USER_EVT_TTS_DATA, NULL);
        break;
    case AI_AUDIO_PLAYER_TTS_STOP:
        PR_DEBUG("audio player -> tts stream stop");
        TUYA_CALL_ERR_LOG(tuya_ai_player_feed(__s_tone_player, NULL, 0));
        __s_tts_play_flag = false;
        ai_user_event_notify(AI_USER_EVT_TTS_STOP, NULL);
        break;
    case AI_AUDIO_PLAYER_TTS_ABORT:
        PR_DEBUG("audio player -> tts stream abort");
        TUYA_CALL_ERR_LOG(tuya_ai_player_feed(__s_tone_player, NULL, 0));
        __s_tts_play_flag = false;
        ai_user_event_notify(AI_USER_EVT_TTS_ABORT, NULL);
        break;
    default:
        break;
    }

    return rt;
}

/**
@brief Play local audio file
@param url Audio file URL
@param song_name Song name (unused)
@param artist Artist name (unused)
@param format Audio format
@param size File size (unused)
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_play_local(char *url, char *song_name, char *artist, int format, int size)
{
    OPERATE_RET rt = OPRT_OK;
	PR_DEBUG("audio player -> play local url: %s", url);
    AI_PLAYER_SRC_E src = (strstr(url, "http://") == url || strstr(url, "https://") == url) ?
                           AI_PLAYER_SRC_URL : AI_PLAYER_SRC_FILE;
    TUYA_CALL_ERR_LOG(tuya_ai_playlist_clear(__s_music_playlist));
    TUYA_CALL_ERR_LOG(tuya_ai_playlist_add(__s_music_playlist, src, url, format));

    return rt;
}

/**
@brief Stop all audio players
@param type Player type to stop (foreground, background, or all)
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_player_stop(AI_AUDIO_PLAYER_TYPE_E type)
{
    OPERATE_RET rt = OPRT_OK;

    PR_DEBUG("audio player -> stop all player");

    switch (type)
    {
    case AI_AUDIO_PLAYER_FG:
        __s_tts_play_flag = false;
        TUYA_CALL_ERR_LOG(tuya_ai_playlist_clear(__s_tone_playlist));
        TUYA_CALL_ERR_LOG(tuya_ai_player_stop(__s_tone_player));
        break;
    case AI_AUDIO_PLAYER_BG:
        TUYA_CALL_ERR_LOG(tuya_ai_playlist_clear(__s_music_playlist));
        TUYA_CALL_ERR_LOG(tuya_ai_player_stop(__s_music_player));
        break;
    case AI_AUDIO_PLAYER_ALL:
        __s_tts_play_flag = false;
        TUYA_CALL_ERR_LOG(tuya_ai_playlist_clear(__s_tone_playlist));
        TUYA_CALL_ERR_LOG(tuya_ai_player_stop(__s_tone_player));
        TUYA_CALL_ERR_LOG(tuya_ai_playlist_clear(__s_music_playlist));
        TUYA_CALL_ERR_LOG(tuya_ai_player_stop(__s_music_player));
        break;
    default:
        break;
    }

    return rt;
}

/**
@brief Play alert audio
@param type Alert type
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_player_alert(AI_AUDIO_ALERT_TYPE_E type)
{
    OPERATE_RET rt = OPRT_OK;

    PR_NOTICE("audio player -> play alert type=%d", type);

#if defined(AI_PLAYER_ALERT_SOURCE_LOCAL) && (AI_PLAYER_ALERT_SOURCE_LOCAL == 1)
    __player_local_alert(type);

#elif defined(AI_AGENT_ENABLE_CLOUD_ALERT) && (AI_AGENT_ENABLE_CLOUD_ALERT == 1)
    __player_cloud_alert(type);

#elif defined(AI_PLAYER_ALERT_SOURCE_CUSTOM) && (AI_PLAYER_ALERT_SOURCE_CUSTOM == 1)
    if(__s_alert_custom_cb) {
       rt = __s_alert_custom_cb(type);
    }else {
        PR_ERR("audio player -> alert custom cb is NULL");
        rt = OPRT_NOT_SUPPORTED;
    }

#endif

    return rt;
}

/**
@brief Set audio player volume (user-facing master volume, applied to hardware output)
@param vol Volume value (0-100)
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_player_set_vol(int vol)
{
    if (vol < 0) {
        vol = 0;
    } else if (vol > 100) {
        vol = 100;
    }

    PR_DEBUG("audio player -> set volume %d", vol);

    /* Drive the global hardware volume so it affects both TTS and music. */
    return tuya_ai_player_set_volume(NULL, vol);
}

/**
@brief Get audio player volume (user-facing master volume)
@param vol Pointer to store volume value
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_player_get_vol(int *vol)
{
    if (vol == NULL) {
        return OPRT_INVALID_PARM;
    }

    return tuya_ai_player_get_volume(NULL, vol);
}

/**
 * @brief Register a custom alert callback function.
 *
 * @param cb Pointer to the custom alert callback function. The callback will be
 *           invoked when an alert event occurs, receiving the alert type as parameter.
 * @return OPERATE_RET Operation result code.
 */
OPERATE_RET ai_audio_player_reg_alert_cb(AI_PLAYER_ALERT_CUSTOM_CB cb)
{
    __s_alert_custom_cb = cb;

    return OPRT_OK;
}
