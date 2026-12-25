/**
 * @file desk_buddy_mode.c
 * @brief Desk Buddy hold-to-talk mode implementation.
 *
 * The generic ai_mode manager owns registration and dispatch. Desk Buddy owns
 * the interaction semantics, timers, and audio/session transitions.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"
#include "tuya_ai_agent.h"

#include "ai_audio_input.h"
#include "ai_audio_player.h"
#include "ai_mode_hold.h"
#include "ai_picture_input.h"
#include "ai_user_event.h"

#include "desk_buddy_mode.h"

#define DESK_BUDDY_WAKEUP_TIME_MS (30U * 1000U)
#define DESK_BUDDY_THINK_TIME_MS  (10U * 1000U)

static AI_MODE_STATE_E sg_mode_set_state = AI_MODE_STATE_INIT;
static AI_MODE_STATE_E sg_mode_cur_state = AI_MODE_STATE_INVALID;
static bool           sg_is_wakeup;
static TIMER_ID       sg_idle_timer;

static void __mode_set_state(AI_MODE_STATE_E state)
{
    if (sg_mode_set_state == state) {
        return;
    }
    PR_DEBUG("[MODE] %s -> %s",
             ai_get_mode_state_str(sg_mode_set_state),
             ai_get_mode_state_str(state));
    sg_mode_set_state = state;
}

static void __mode_enter_idle(void)
{
    if (sg_idle_timer != NULL) {
        tal_sw_timer_stop(sg_idle_timer);
    }
    ai_audio_input_wakeup_set(false);
    sg_is_wakeup = false;
}

static void __mode_enter_listen(void)
{
    if (sg_idle_timer != NULL) {
        tal_sw_timer_start(sg_idle_timer, DESK_BUDDY_WAKEUP_TIME_MS, TAL_TIMER_ONCE);
    }
    sg_is_wakeup = true;
    ai_audio_input_wakeup_set(true);
}

static void __mode_enter_upload(void)
{
    if (sg_idle_timer != NULL) {
        tal_sw_timer_stop(sg_idle_timer);
    }
    sg_is_wakeup = false;
    ai_audio_input_wakeup_set(false);
    tuya_ai_input_stop();
}

static void __mode_enter_wait_asr(void)
{
    if (sg_idle_timer != NULL) {
        tal_sw_timer_start(sg_idle_timer, DESK_BUDDY_WAKEUP_TIME_MS, TAL_TIMER_ONCE);
    }
    ai_audio_input_wakeup_set(false);
}

static void __mode_enter_think(void)
{
    if (sg_idle_timer != NULL) {
        tal_sw_timer_start(sg_idle_timer, DESK_BUDDY_THINK_TIME_MS, TAL_TIMER_ONCE);
    }
    ai_audio_input_wakeup_set(false);
}

static void __mode_enter_speak(void)
{
    if (sg_idle_timer != NULL) {
        tal_sw_timer_stop(sg_idle_timer);
    }
}

static void __mode_idle_timer_cb(TIMER_ID timer_id, void *arg)
{
    (void)arg;
    if (ai_audio_player_is_playing()) {
        tal_sw_timer_start(timer_id, DESK_BUDDY_WAKEUP_TIME_MS, TAL_TIMER_ONCE);
        return;
    }
    PR_WARN("[MODE] idle timeout");
    __mode_set_state(AI_MODE_STATE_IDLE);
}

static OPERATE_RET __mode_init(void)
{
    OPERATE_RET rt;

    ai_audio_input_wakeup_mode_set(AI_AUDIO_VAD_MANUAL);
    TUYA_CALL_ERR_RETURN(tal_sw_timer_create(__mode_idle_timer_cb, NULL, &sg_idle_timer));
    tuya_ai_agent_server_vad_ctrl(false);

    sg_mode_set_state = AI_MODE_STATE_IDLE;
    sg_mode_cur_state = AI_MODE_STATE_INVALID;
    sg_is_wakeup = false;
    return OPRT_OK;
}

static OPERATE_RET __mode_deinit(void)
{
    if (sg_idle_timer != NULL) {
        tal_sw_timer_stop(sg_idle_timer);
    }
    tuya_ai_input_stop();
    tuya_ai_agent_server_vad_ctrl(true);
    sg_mode_cur_state = AI_MODE_STATE_INVALID;
    return OPRT_OK;
}

static OPERATE_RET __mode_task(void *args)
{
    (void)args;

    if (sg_mode_cur_state == sg_mode_set_state) {
        return OPRT_OK;
    }

    switch (sg_mode_set_state) {
    case AI_MODE_STATE_IDLE:
        __mode_enter_idle();
        break;
    case AI_MODE_STATE_LISTEN:
        __mode_enter_listen();
        break;
    case AI_MODE_STATE_UPLOAD:
        __mode_enter_upload();
        sg_mode_cur_state = AI_MODE_STATE_UPLOAD;
        ai_user_event_notify(AI_USER_EVT_MODE_STATE_UPDATE, (void *)sg_mode_cur_state);
        if (sg_mode_set_state == AI_MODE_STATE_UPLOAD) {
            __mode_set_state(AI_MODE_STATE_WAIT_ASR);
        }
        return OPRT_OK;
    case AI_MODE_STATE_WAIT_ASR:
        __mode_enter_wait_asr();
        break;
    case AI_MODE_STATE_THINK:
        __mode_enter_think();
        break;
    case AI_MODE_STATE_SPEAK:
        __mode_enter_speak();
        break;
    default:
        return OPRT_OK;
    }

    sg_mode_cur_state = sg_mode_set_state;
    ai_user_event_notify(AI_USER_EVT_MODE_STATE_UPDATE, (void *)sg_mode_cur_state);
    return OPRT_OK;
}

static OPERATE_RET __mode_event(AI_NOTIFY_EVENT_T *event)
{
    TUYA_CHECK_NULL_RETURN(event, OPRT_INVALID_PARM);

    switch (event->type) {
    case AI_USER_EVT_ASR_EMPTY:
    case AI_USER_EVT_ASR_ERROR:
    case AI_USER_EVT_VAD_TIMEOUT:
        __mode_set_state(AI_MODE_STATE_IDLE);
        break;
    case AI_USER_EVT_ASR_OK:
        __mode_set_state(AI_MODE_STATE_THINK);
        break;
    case AI_USER_EVT_TTS_PRE:
        __mode_set_state(AI_MODE_STATE_SPEAK);
        break;
    case AI_USER_EVT_PLAY_END:
    case AI_USER_EVT_PLAY_CTL_END:
        __mode_set_state(sg_is_wakeup ? AI_MODE_STATE_LISTEN : AI_MODE_STATE_IDLE);
        break;
    default:
        break;
    }
    return OPRT_OK;
}

static AI_MODE_STATE_E __mode_get_state(void)
{
    return sg_mode_set_state;
}

static OPERATE_RET __mode_client_run(void *data)
{
    (void)data;
    PR_NOTICE("[MODE] AI client ready");
    __mode_set_state(AI_MODE_STATE_IDLE);
    return OPRT_OK;
}

static OPERATE_RET __mode_vad_change(AI_AUDIO_VAD_STATE_E vad_state)
{
    if (vad_state == AI_AUDIO_VAD_START) {
        tuya_ai_agent_set_scode(AI_AGENT_SCODE_DEFAULT);
#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
        if (ai_picture_input_get_num()) {
            tuya_ai_input_start(true);
            ai_picture_input_from_album();
        } else {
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
static OPERATE_RET __mode_key(TDL_BUTTON_TOUCH_EVENT_E event, void *arg)
{
    (void)arg;

    switch (event) {
    case TDL_BUTTON_LONG_PRESS_START:
        ai_user_event_notify(AI_USER_EVT_KEY_WAKEUP, NULL);
        __mode_set_state(AI_MODE_STATE_LISTEN);
        break;
    case TDL_BUTTON_PRESS_UP:
        if (sg_is_wakeup) {
            __mode_set_state(AI_MODE_STATE_UPLOAD);
        }
        break;
    case TDL_BUTTON_PRESS_SINGLE_CLICK:
        ai_audio_player_stop(AI_AUDIO_PLAYER_ALL);
        ai_audio_input_wakeup_set(false);
        ai_audio_input_reset();
        if (sg_is_wakeup) tuya_ai_input_stop();
        tuya_ai_agent_event(AI_EVENT_CHAT_BREAK, 0);
        sg_is_wakeup = false;
        __mode_set_state(AI_MODE_STATE_IDLE);
        break;
    default:
        break;
    }
    return OPRT_OK;
}
#endif

OPERATE_RET desk_buddy_mode_register(void)
{
    AI_MODE_HANDLE_T handle = {0};

    handle.name = "desk_buddy_hold";
    handle.init = __mode_init;
    handle.deinit = __mode_deinit;
    handle.task = __mode_task;
    handle.handle_event = __mode_event;
    handle.get_state = __mode_get_state;
    handle.client_run = __mode_client_run;
#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
    handle.vad_change = __mode_vad_change;
#endif
#if defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1)
    handle.handle_key = __mode_key;
#endif

    return ai_mode_register(DESK_BUDDY_CHAT_MODE, &handle);
}
