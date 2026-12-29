/**
 * @file a100_capture.c
 * @brief Nonblocking PCM capture and VAD for the A100 mode thread.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
#include "tal_api.h"
#include "tuya_ai_agent.h"
#include "ai_manage_mode.h"
#include "tdl_audio_manage.h"
#include "tkl_vad.h"
#include "ai_mode_a100.h"
#include <string.h>

// Single TDL producer and mode-thread consumer. No locks or network calls in the microphone callback.
#define CAPACITY 16384u
#define SLICE    2560u
static uint8_t  pcm[CAPACITY];
static uint32_t produced, consumed;
static bool     listening, speech;

static void microphone(TDL_AUDIO_FRAME_FORMAT_E format, TDL_AUDIO_STATUS_E status, uint8_t *data, uint32_t len)
{
    if (!data || !__atomic_load_n(&listening, __ATOMIC_ACQUIRE))
        return;
    uint32_t pos        = __atomic_load_n(&produced, __ATOMIC_RELAXED);
    uint32_t free_bytes = CAPACITY - (pos - __atomic_load_n(&consumed, __ATOMIC_ACQUIRE));
    if (len > free_bytes)
        return;
    uint32_t offset = pos % CAPACITY;
    uint32_t first  = len < CAPACITY - offset ? len : CAPACITY - offset;
    memcpy(pcm + offset, data, first);
    memcpy(pcm, data + first, len - first);
    __atomic_store_n(&produced, pos + len, __ATOMIC_RELEASE);
}

void a100_capture_enable(bool enable)
{
    __atomic_store_n(&listening, enable, __ATOMIC_RELEASE);
}

void a100_capture_reset(void)
{
    speech = false;
    __atomic_store_n(&consumed, __atomic_load_n(&produced, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
    tkl_vad_stop();
    tkl_vad_start();
}

void a100_capture_poll(void)
{
    if (!__atomic_load_n(&listening, __ATOMIC_ACQUIRE))
        return;
    static uint8_t chunk[SLICE];
    bool           active = tkl_vad_get_status() == TKL_VAD_STATUS_SPEECH;
    uint32_t       end    = __atomic_load_n(&produced, __ATOMIC_ACQUIRE);
    uint32_t       pos    = __atomic_load_n(&consumed, __ATOMIC_RELAXED);
    if (active && !speech)
        ai_mode_vad_change(AI_AUDIO_VAD_START);
    if (!active && !speech) {
        // Keep 320 ms of 16 kHz mono pre-roll.
        if (end - pos > 10240u)
            pos = end - 10240u;
    } else {
        while (end != pos && (!active || end - pos >= SLICE) && a100_voice_sending()) {
            uint32_t size   = end - pos < SLICE ? end - pos : SLICE;
            uint32_t offset = pos % CAPACITY;
            uint32_t first  = size < CAPACITY - offset ? size : CAPACITY - offset;
            memcpy(chunk, pcm + offset, first);
            memcpy(chunk + first, pcm, size - first);
            pos += size;
            uint64_t now = tal_system_get_millisecond();
            if (a100_voice_sending())
                tuya_ai_audio_input(now, now, chunk, size, size);
        }
    }
    __atomic_store_n(&consumed, pos, __ATOMIC_RELEASE);
    if (!active && speech)
        ai_mode_vad_change(AI_AUDIO_VAD_STOP);
    speech = active;
}

OPERATE_RET a100_capture_init(void)
{
    OPERATE_RET        rt    = OPRT_OK;
    TDL_AUDIO_HANDLE_T audio = NULL;
    TKL_VAD_CONFIG_T   vad   = {.sample_rate       = 16000,
                                .channel_num       = 1,
                                .speech_min_ms     = 200,
                                .noise_min_ms      = 1000,
                                .frame_duration_ms = 10,
                                .scale             = 1.0f};
    TUYA_CALL_ERR_RETURN(tdl_audio_find(AUDIO_CODEC_NAME, &audio));
    TUYA_CALL_ERR_RETURN(tdl_audio_open(audio, microphone));
    TUYA_CALL_ERR_RETURN(tkl_vad_init(&vad));
    TUYA_CALL_ERR_RETURN(tkl_vad_start());
    return OPRT_OK;
}
