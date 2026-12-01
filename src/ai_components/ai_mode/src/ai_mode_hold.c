/**
 * @file ai_mode_hold.c
 * @brief ai_mode_hold module is used to 
 * @version 0.1
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 */

#include "tuya_cloud_types.h"

#if defined(ENABLE_COMP_AI_MODE_HOLD) && (ENABLE_COMP_AI_MODE_HOLD == 1)

#include "tal_api.h"
#include "tuya_ai_agent.h"

#if defined(ENABLE_LED) && (ENABLE_LED == 1)
#include "tdl_led_manage.h"
#endif

#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
#include "ai_picture_input.h"
#endif

#include "lang_config.h"
#include "ai_user_event.h"

#include "mix_method.h"

#include "ai_audio_input.h"
#include "ai_audio_player.h"
#include "ai_manage_mode.h"
#include "ai_mode_hold.h"
/***********************************************************
************************macro define************************
***********************************************************/
#define MODE_STATE_CHANGE(_old, _new) \
do { \
    PR_DEBUG("mode hold state change form %s to %s", ai_get_mode_state_str(_old),\
                                                     ai_get_mode_state_str(_new));\
    _old = _new; \
}while (0)

#define AI_CHAT_WAKEUP_TIME_MS     (30 * 1000)      // 30sec
#define AI_CHAT_THINK_TIME_MS      (10 * 1000)      // 10sec without NLG/player start

/***********************************************************
***********************typedef define***********************
***********************************************************/


/***********************************************************
***********************variable define**********************
***********************************************************/
#if defined(ENABLE_LED) && (ENABLE_LED == 1)
static TDL_LED_HANDLE_T sg_led_hdl = NULL;
#endif

static AI_MODE_STATE_E sg_mode_set_state = AI_MODE_STATE_INIT;
static AI_MODE_STATE_E sg_mode_cur_state = AI_MODE_STATE_INVALID;
static bool            sg_is_wakeup = false;
static TIMER_ID        sg_enter_idle_timer = NULL;
static uint32_t        sg_wakeup_time_ms = AI_CHAT_WAKEUP_TIME_MS;
static uint64_t        sg_upload_done_ms = 0;
static uint64_t        sg_asr_done_ms = 0;
/***********************************************************
***********************function define**********************
***********************************************************/
static void __ai_mode_enter_idle(void)
{
#if defined(ENABLE_LED) && (ENABLE_LED == 1)
    if (sg_led_hdl != NULL) {
        tdl_led_set_status(sg_led_hdl, TDL_LED_OFF);
    }
#endif

    tal_sw_timer_stop(sg_enter_idle_timer);

    //disable wakeup
    ai_audio_input_wakeup_set(false);

    sg_is_wakeup = false;
}

static void __ai_mode_enter_listen(void)
{
#if defined(ENABLE_LED) && (ENABLE_LED == 1)
    if (sg_led_hdl != NULL) {
        tdl_led_flash(sg_led_hdl, 500);
    }
#endif

    tal_sw_timer_start(sg_enter_idle_timer, sg_wakeup_time_ms, TAL_TIMER_ONCE);

    sg_is_wakeup = true;
    ai_audio_input_wakeup_set(true);
    sg_upload_done_ms = 0;
    sg_asr_done_ms = 0;
}

static void __ai_mode_enter_upload(void)
{
    uint64_t start_ms = tal_system_get_millisecond();
    /* LISTEN arms the 30 s idle timer. UPLOAD can legitimately wait for the
     * cloud ASR while a slow uplink drains; leaving the timer armed races the
     * later UPLOAD->IDLE transition with the timer callback. */
    tal_sw_timer_stop(sg_enter_idle_timer);

    sg_is_wakeup = false;
    ai_audio_input_wakeup_set(false);

    // stop vad, stop session
    tuya_ai_input_stop();

    sg_upload_done_ms = tal_system_get_millisecond();
    PR_NOTICE("[AI_TIMING] audio upload drained in %llu ms",
              (unsigned long long)(sg_upload_done_ms - start_ms));
}

static void __ai_mode_enter_wait_asr(void)
{
    tal_sw_timer_start(sg_enter_idle_timer, sg_wakeup_time_ms, TAL_TIMER_ONCE);
    ai_audio_input_wakeup_set(false);
}

static void __ai_mode_enter_think(void)
{
#if defined(ENABLE_LED) && (ENABLE_LED == 1)
    if (sg_led_hdl != NULL) {
        tdl_led_flash(sg_led_hdl, 2000);
    }
#endif

    tal_sw_timer_start(sg_enter_idle_timer, AI_CHAT_THINK_TIME_MS, TAL_TIMER_ONCE);

    ai_audio_input_wakeup_set(false);
}

static void __ai_mode_enter_speak(void)
{
#if defined(ENABLE_LED) && (ENABLE_LED == 1)
    if (sg_led_hdl != NULL) {
        tdl_led_set_status(sg_led_hdl, TDL_LED_ON);
    }
#endif

    tal_sw_timer_stop(sg_enter_idle_timer);
}

static void __ai_mode_enter_idle_time_cb(TIMER_ID timer_id, void *arg)
{
    if (ai_audio_player_is_playing()) {
        //! if player is playing, start idle timer again
        PR_NOTICE("player is playing, idle timer reset");
        tal_sw_timer_start(timer_id, sg_wakeup_time_ms, TAL_TIMER_ONCE);
        return;
    } 

    PR_WARN("mode hold %s timeout, returning to IDLE", ai_get_mode_state_str(sg_mode_set_state));
    MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_IDLE);
}

static OPERATE_RET __ai_mode_hold_init(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(ENABLE_LED) && (ENABLE_LED == 1)
    /* LED is an auxiliary indicator: tolerate the device not being
     * registered (board did not enable LED, or LED name mismatch) so
     * that chat mode can still start. Without this guard a missing
     * LED makes the whole AI chat mode init fail with rt=-2. */
    sg_led_hdl = tdl_led_find_dev(LED_NAME);
    if (sg_led_hdl != NULL) {
        OPERATE_RET led_rt = tdl_led_open(sg_led_hdl);
        if (led_rt != OPRT_OK) {
            PR_WARN("LED open failed (rt=%d), continuing without LED", led_rt);
            sg_led_hdl = NULL;
        }
    } else {
        PR_WARN("LED \"%s\" not registered, continuing without LED", LED_NAME);
    }
#endif

    //set vad mode
    ai_audio_input_wakeup_mode_set(AI_AUDIO_VAD_MANUAL);

    //create idle timer
    TUYA_CALL_ERR_RETURN(tal_sw_timer_create(__ai_mode_enter_idle_time_cb, NULL, &sg_enter_idle_timer));

    // disable vad
    tuya_ai_agent_server_vad_ctrl(false);

    MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_IDLE);

    sg_is_wakeup = false;

    return rt;
}

static OPERATE_RET __ai_mode_hold_deinit(void)
{
    tuya_ai_input_stop();

    sg_mode_cur_state = AI_MODE_STATE_INVALID;

    tuya_ai_agent_server_vad_ctrl(true);

    return OPRT_OK;
}

static OPERATE_RET __ai_mode_hold_task(void *args)
{
    if(sg_mode_cur_state == sg_mode_set_state) {
        return OPRT_OK;
    }

    switch(sg_mode_set_state) {
        case AI_MODE_STATE_IDLE: {
            __ai_mode_enter_idle();
        }
        break;
        case AI_MODE_STATE_LISTEN: {
            __ai_mode_enter_listen();
        }
        break;
        case AI_MODE_STATE_UPLOAD: {
            __ai_mode_enter_upload();
            sg_mode_cur_state = AI_MODE_STATE_UPLOAD;
            ai_user_event_notify(AI_USER_EVT_MODE_STATE_UPDATE, (void *)sg_mode_cur_state);
            if (sg_mode_set_state == AI_MODE_STATE_UPLOAD) {
                MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_WAIT_ASR);
            }
            return OPRT_OK;
        }
        case AI_MODE_STATE_WAIT_ASR: {
            __ai_mode_enter_wait_asr();
        }
        break;
        case AI_MODE_STATE_THINK: {
            __ai_mode_enter_think();
        }
        break;
        case AI_MODE_STATE_SPEAK: {
            __ai_mode_enter_speak();
        }
        break;
        default:
        break;
    }

    sg_mode_cur_state = sg_mode_set_state;

    ai_user_event_notify(AI_USER_EVT_MODE_STATE_UPDATE, (void *)sg_mode_cur_state);  

    return OPRT_OK;
}

static OPERATE_RET __ai_mode_hold_handle_event(AI_NOTIFY_EVENT_T *event)
{
    TUYA_CHECK_NULL_RETURN(event, OPRT_INVALID_PARM);
    
    if(event->type != AI_USER_EVT_MIC_DATA && event->type != AI_USER_EVT_TTS_DATA) {
        PR_DEBUG("[====ai_hold] event type: %d", event->type);
    }

    switch (event->type) {
        case AI_USER_EVT_ASR_EMPTY: {
            if (sg_upload_done_ms != 0) {
                PR_NOTICE("[AI_TIMING] empty ASR returned after upload drained in %llu ms",
                          (unsigned long long)(tal_system_get_millisecond() - sg_upload_done_ms));
            }
            MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_IDLE);
        }
        break;
        case AI_USER_EVT_ASR_ERROR: {
            MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_IDLE);
        }
        break;
        case AI_USER_EVT_ASR_OK: {
            sg_asr_done_ms = tal_system_get_millisecond();
            if (sg_upload_done_ms != 0) {
                PR_NOTICE("[AI_TIMING] ASR returned after upload drained in %llu ms",
                          (unsigned long long)(sg_asr_done_ms - sg_upload_done_ms));
            }
            MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_THINK);
        }
        break;
        case AI_USER_EVT_TEXT_STREAM_START: {
            if (sg_asr_done_ms != 0) {
                PR_NOTICE("[AI_TIMING] NLG started after ASR in %llu ms",
                          (unsigned long long)(tal_system_get_millisecond() - sg_asr_done_ms));
            }
        }
        break;
        case AI_USER_EVT_TTS_PRE: {
            if (sg_asr_done_ms != 0) {
                PR_NOTICE("[AI_TIMING] TTS started after ASR in %llu ms",
                          (unsigned long long)(tal_system_get_millisecond() - sg_asr_done_ms));
            }
            MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_SPEAK);
        }
        break;
        case AI_USER_EVT_PLAY_CTL_END:
        case AI_USER_EVT_PLAY_END:{
            MODE_STATE_CHANGE(sg_mode_set_state, (sg_is_wakeup == true)? AI_MODE_STATE_LISTEN : AI_MODE_STATE_IDLE);
        }
        break;        
        default:
        break;
    }

    return OPRT_OK;
}

static AI_MODE_STATE_E __ai_mode_hold_get_state(void)
{
    return sg_mode_set_state;
}

static OPERATE_RET __ai_mode_hold_client_run(void *data)
{
    PR_NOTICE("connected to server");

    MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_IDLE);

    return OPRT_OK;
}

static OPERATE_RET __ai_mode_hold_vad_change(AI_AUDIO_VAD_STATE_E vad_flag)
{
    PR_DEBUG("[====ai_hold] vad: [%d]", vad_flag); 

    if (AI_AUDIO_VAD_START == vad_flag) {
        tuya_ai_agent_set_scode(AI_AGENT_SCODE_DEFAULT);

#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
        if(ai_picture_input_get_num()) {
            tuya_ai_input_start(true);
            ai_picture_input_from_album();
        }else {
            tuya_ai_input_start(false);
        }
#else
        tuya_ai_input_start(false);
#endif
    } else {
        tuya_ai_input_stop();
    }

    return OPRT_OK;
}


#if defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1)
static OPERATE_RET __ai_mode_hold_handle_key(TDL_BUTTON_TOUCH_EVENT_E event, void *arg)
{
    OPERATE_RET rt = OPRT_OK;

    switch(event) {
        case TDL_BUTTON_PRESS_SINGLE_CLICK: {
            ai_audio_player_stop(AI_AUDIO_PLAYER_ALL);
            ai_audio_input_reset();
            tuya_ai_agent_event(AI_EVENT_CHAT_BREAK, 0);

            MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_IDLE);
            sg_is_wakeup = false;
        }
        break;
        case TDL_BUTTON_LONG_PRESS_START: {
            ai_user_event_notify(AI_USER_EVT_KEY_WAKEUP, NULL); // wake HW (e.g. resume codec from ULP) before capture
            MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_LISTEN);
        }
        break;
        case TDL_BUTTON_PRESS_UP: {
            if(sg_is_wakeup) {
                MODE_STATE_CHANGE(sg_mode_set_state, AI_MODE_STATE_UPLOAD);
            }
        }
        break;
        default:
            break;
    }

    return rt;

}
#endif

OPERATE_RET ai_mode_hold_register(void)
{
    OPERATE_RET rt = OPRT_OK;
    AI_MODE_HANDLE_T handle;

    memset(&handle, 0, sizeof(AI_MODE_HANDLE_T));

    handle.name         = HOLD_TALK;
    handle.init         = __ai_mode_hold_init;
    handle.deinit       = __ai_mode_hold_deinit;
    handle.task         = __ai_mode_hold_task;
    handle.handle_event = __ai_mode_hold_handle_event;
    handle.get_state    = __ai_mode_hold_get_state;
    handle.client_run   = __ai_mode_hold_client_run;
    handle.vad_change   = __ai_mode_hold_vad_change;

#if defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1)
    handle.handle_key   = __ai_mode_hold_handle_key;
#endif   

    TUYA_CALL_ERR_RETURN(ai_mode_register(AI_CHAT_MODE_HOLD, &handle));

    return rt;
}

#else

OPERATE_RET ai_mode_hold_register(void)
{
    return OPRT_NOT_SUPPORTED;
}

#endif
