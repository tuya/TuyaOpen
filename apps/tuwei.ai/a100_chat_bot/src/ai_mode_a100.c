/**
 * @file ai_mode_a100.c
 * @brief A100 ai mode a100.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
/* A100 shares one microphone and conversation across both modes. */
#include "tuya_cloud_types.h"
#if BOARD_CHOICE_TUWEI_T5AI_A100 && ENABLE_COMP_AI_MODE_WAKEUP && ENABLE_COMP_AI_MODE_FREE
#include "tal_api.h"
#include "tuya_ai_agent.h"

#include "ai_audio_player.h"
#include "ai_manage_mode.h"
#include "ai_mode_a100.h"

// The controls task owns user inactivity. Keep the existing stalled reply watchdog.
#define REPLY_TIMEOUT_MS 30000u

// The mode task owns hardware transitions. Callbacks can run on the recorder,
// player and MQTT threads, including synchronously from player_stop().
static AI_MODE_STATE_E phase = AI_MODE_STATE_IDLE;
static AI_MODE_STATE_E shown = AI_MODE_STATE_INVALID;
static uint32_t        since;
static unsigned        pending;
enum { NONE, ENTER, EXIT_CHAT };
static bool capturing;

static AI_MODE_STATE_E state(void)
{
    return __atomic_load_n(&phase, __ATOMIC_ACQUIRE);
}

static bool transition(AI_MODE_STATE_E from, AI_MODE_STATE_E to)
{
    return __atomic_compare_exchange_n(&phase, &from, to, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static bool free_mode(void)
{
    AI_CHAT_MODE_E mode;
    return ai_mode_get_curr_mode(&mode) == OPRT_OK && mode == AI_CHAT_MODE_FREE;
}

static void request_entry(void)
{
    unsigned empty = NONE;
    __atomic_compare_exchange_n(&pending, &empty, ENTER, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static OPERATE_RET key(TDL_BUTTON_TOUCH_EVENT_E event, void *arg)
{
    if (event == TDL_BUTTON_PRESS_SINGLE_CLICK && state() != AI_MODE_STATE_LISTEN) {
        request_entry();
    }
    return OPRT_OK;
}

static void request_exit(void)
{
    __atomic_store_n(&pending, EXIT_CHAT, __ATOMIC_RELEASE);
    __atomic_store_n(&phase, AI_MODE_STATE_IDLE, __ATOMIC_RELEASE);
}

bool a100_voice_sending(void)
{
    return state() == AI_MODE_STATE_LISTEN && __atomic_load_n(&capturing, __ATOMIC_ACQUIRE);
}

bool a100_voice_accept_reply(void)
{
    AI_MODE_STATE_E s = state();
    return s == AI_MODE_STATE_UPLOAD || s == AI_MODE_STATE_THINK || s == AI_MODE_STATE_SPEAK;
}

static OPERATE_RET on_event(AI_NOTIFY_EVENT_T *event)
{
    AI_MODE_STATE_E s = state();
    switch (event->type) {
    case AI_USER_EVT_EXIT:
        request_exit();
        break;
    case AI_USER_EVT_ASR_EMPTY:
    case AI_USER_EVT_ASR_ERROR:
        if (s == AI_MODE_STATE_UPLOAD || s == AI_MODE_STATE_THINK) {
            transition(s, AI_MODE_STATE_LISTEN);
        }
        break;
    case AI_USER_EVT_ASR_OK:
        transition(AI_MODE_STATE_UPLOAD, AI_MODE_STATE_THINK);
        break;
    case AI_USER_EVT_TTS_PRE:
        if (s == AI_MODE_STATE_UPLOAD || s == AI_MODE_STATE_THINK) {
            transition(s, AI_MODE_STATE_SPEAK);
        }
        break;
    case AI_USER_EVT_PLAY_END:
    case AI_USER_EVT_PLAY_CTL_END:
        transition(AI_MODE_STATE_SPEAK, AI_MODE_STATE_LISTEN);
        break;
    default:
        break;
    }
    return OPRT_OK;
}

static OPERATE_RET vad(AI_AUDIO_VAD_STATE_E flag)
{
    AI_MODE_STATE_E s = state();
    if (flag == AI_AUDIO_VAD_START) {
        if (s == AI_MODE_STATE_IDLE || !tuya_ai_agent_is_ready() || __atomic_load_n(&capturing, __ATOMIC_ACQUIRE) ||
            (s != AI_MODE_STATE_LISTEN && !free_mode()) || !transition(s, AI_MODE_STATE_LISTEN)) {
            return OPRT_OK;
        }
        if (s != AI_MODE_STATE_LISTEN) {
            // Keep the VAD pre-roll for the interrupting utterance.
            ai_audio_player_stop(AI_AUDIO_PLAYER_ALL);
        }
        if (state() == AI_MODE_STATE_LISTEN) {
            tuya_ai_agent_set_scode(AI_AGENT_SCODE_DEFAULT);
            tuya_ai_input_start(s != AI_MODE_STATE_LISTEN);
            __atomic_store_n(&capturing, true, __ATOMIC_RELEASE);
        }
    } else if (__atomic_exchange_n(&capturing, false, __ATOMIC_ACQ_REL)) {
        transition(AI_MODE_STATE_LISTEN, AI_MODE_STATE_UPLOAD);
        tuya_ai_input_stop();
    }
    return OPRT_OK;
}

static void stop_turn(void)
{
    a100_capture_enable(false);
    if (__atomic_exchange_n(&capturing, false, __ATOMIC_ACQ_REL)) {
        tuya_ai_input_stop();
    }
    if (tuya_ai_agent_is_ready())
        tuya_ai_output_stop(true);
    ai_audio_player_stop(AI_AUDIO_PLAYER_ALL);
    if (tuya_ai_agent_is_ready())
        tuya_ai_agent_event(AI_EVENT_CHAT_BREAK, 0);
    a100_capture_reset();
}

static OPERATE_RET run(void *args)
{
    unsigned        cmd = __atomic_exchange_n(&pending, NONE, __ATOMIC_ACQ_REL);
    uint32_t        now = tal_system_get_millisecond();
    AI_MODE_STATE_E s   = state();
    // MQTT can be online before the speech service is ready. Show the panda
    // immediately, but open the microphone only once the service can accept input.
    static bool waiting;

    if (cmd == ENTER && !tuya_ai_agent_is_ready()) {
        waiting = true;
        since   = now;
        __atomic_store_n(&phase, AI_MODE_STATE_LISTEN, __ATOMIC_RELEASE);
        shown = AI_MODE_STATE_LISTEN;
        ai_user_event_notify(AI_USER_EVT_MODE_STATE_UPDATE, (void *)(uintptr_t)shown);
        return OPRT_OK;
    }
    if (waiting) {
        if (cmd == EXIT_CHAT || s == AI_MODE_STATE_IDLE || (uint32_t)(now - since) >= 5000u) {
            cmd = EXIT_CHAT;
        } else if (!tuya_ai_agent_is_ready()) {
            return OPRT_OK;
        } else {
            cmd = ENTER;
        }
        waiting = false;
    }
    if (cmd == ENTER && tuya_ai_agent_is_ready()) {
        __atomic_store_n(&phase, AI_MODE_STATE_IDLE, __ATOMIC_RELEASE);
        stop_turn();
        if (__atomic_load_n(&pending, __ATOMIC_ACQUIRE) != EXIT_CHAT) {
            transition(AI_MODE_STATE_IDLE, AI_MODE_STATE_LISTEN);
        }
        shown = AI_MODE_STATE_INVALID;
    } else if (cmd == EXIT_CHAT ||
               (s != AI_MODE_STATE_IDLE &&
                (!tuya_ai_agent_is_ready() ||
                 (s != AI_MODE_STATE_LISTEN && s == shown && (uint32_t)(now - since) >= REPLY_TIMEOUT_MS &&
                  !__atomic_load_n(&capturing, __ATOMIC_ACQUIRE) && !ai_audio_player_is_playing())))) {
        __atomic_store_n(&phase, AI_MODE_STATE_IDLE, __ATOMIC_RELEASE);
        stop_turn();
    }
    s = state();

    if (s != shown) {
        since              = now;
        bool interruptible = free_mode();
        bool listen        = s == AI_MODE_STATE_LISTEN || (s != AI_MODE_STATE_IDLE && interruptible);
        if (listen && !interruptible && shown != AI_MODE_STATE_INVALID) {
            a100_capture_reset();
        }
        a100_capture_enable(listen);
        shown = s;
        PR_NOTICE("A100 voice mode=%d state=%d", interruptible, s);
        ai_user_event_notify(AI_USER_EVT_MODE_STATE_UPDATE, (void *)(uintptr_t)s);
    }
    return OPRT_OK;
}

OPERATE_RET a100_voice_register(void)
{
    AI_MODE_HANDLE_T handle = {
        .name         = "Wake word",
        .task         = run,
        .get_state    = state,
        .handle_event = on_event,
        .handle_key   = key,
        .vad_change   = vad,
    };
    OPERATE_RET rt = ai_mode_register(AI_CHAT_MODE_WAKEUP, &handle);
    if (rt != OPRT_OK) {
        return rt;
    }
    handle.name = "Free talk";
    return ai_mode_register(AI_CHAT_MODE_FREE, &handle);
}
#endif
