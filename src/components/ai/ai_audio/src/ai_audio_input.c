/**
 * @file ai_audio_input.c
 * @brief AI audio input module implementation
 *
 * This module implements audio input processing with VAD (Voice Activity Detection)
 * support. It handles audio frame collection, ring buffer management, and provides
 * both manual and automatic VAD modes.
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 *
 */

#include "tuya_cloud_types.h"
#include "tuya_ringbuf.h"
#include "tkl_vad.h"

#include "tal_api.h"

#include "tdl_audio_manage.h"
#include "stop_watch.h"
#include "ai_audio_input.h"
#include "ai_user_event.h"
#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
#include "ai_audio_encoder.h"
#include <string.h>
#endif
/***********************************************************
************************macro define************************
***********************************************************/
#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
#ifndef AI_AUDIO_OPUS_STACK_SIZE
#define AI_AUDIO_OPUS_STACK_SIZE (28 * 1024)
#endif
#define AI_AUDIO_RECORD_STACK_SIZE AI_AUDIO_OPUS_STACK_SIZE
#else
#define AI_AUDIO_RECORD_STACK_SIZE (2 * 1024 + 512)
#endif

#define AI_AUDIO_RECORD_IDLE_SLEEP_MS (10U)
#define AI_AUDIO_RECORD_POLL_SLEEP_MS (5U)
#define AI_AUDIO_VAD_PRE_ROLL_MS      (300U)
#if defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM == 1)
#define AI_AUDIO_RECORD_RB_EXTRA_MS   (4000U)
#endif

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef struct {
    bool enable;
    bool wakeup_flag;

    AI_AUDIO_VAD_MODE_E  vad_mode;
    AI_AUDIO_VAD_STATE_E vad_flag;
    uint16_t             vad_size;
    uint32_t             rb_size;
    THREAD_HANDLE        vad_task;
    SEM_HANDLE           task_exit_sem; // posted by the record task's exit cb; stop() waits on it
    TUYA_RINGBUFF_T      ringbuf;
    MUTEX_HANDLE         mutex;

    uint16_t        slice_size;
    AI_AUDIO_OUTPUT output_cb;
    uint32_t        reset_seq;
#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
    AI_AUDIO_ENCODER_HANDLE_T encoder;
    MUTEX_HANDLE              encoder_mutex;
    uint32_t                  encoder_reset_seq;
    uint32_t                  opus_frame_pcm_bytes;
    uint16_t                  opus_frame_out_bytes;
#endif
} AI_AUDIO_RECODER_T;

/***********************************************************
***********************variable define**********************
***********************************************************/
static AI_AUDIO_RECODER_T  *sg_recorder  = NULL;
static TDL_AUDIO_HANDLE_T   sg_audio_hdl = NULL;
static AI_AUDIO_INPUT_CFG_T sg_input_cfg = {0}; // saved at init, used by ai_audio_input_reinit
/***********************************************************
***********************function define**********************
***********************************************************/
#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
#define AI_AUDIO_OPUS_STACK_BATCH_FRAMES (8U)

typedef struct {
    uint8_t  *buf;
    uint32_t  buf_size;
    uint32_t  used;
    uint16_t *frame_lens;
    uint32_t  frame_cap;
    uint32_t  frame_cnt;
} AI_AUDIO_OPUS_BATCH_T;

static int __audio_encoder_collect_cb(uint8_t *data, uint16_t len, void *user_data)
{
    AI_AUDIO_OPUS_BATCH_T *batch = (AI_AUDIO_OPUS_BATCH_T *)user_data;
    if (NULL == batch || NULL == data || 0U == len) {
        return OPRT_INVALID_PARM;
    }
    if ((batch->frame_cnt >= batch->frame_cap) || ((batch->buf_size - batch->used) < (uint32_t)len)) {
        PR_ERR("opus batch overflow: cnt=%u/%u used=%u+%u/%u", (unsigned int)batch->frame_cnt,
               (unsigned int)batch->frame_cap, (unsigned int)batch->used, (unsigned int)len,
               (unsigned int)batch->buf_size);
        return OPRT_BUFFER_NOT_ENOUGH;
    }

    memcpy(batch->buf + batch->used, data, len);
    batch->used += len;
    batch->frame_lens[batch->frame_cnt++] = len;
    return OPRT_OK;
}
#endif

static void __audio_input_invalidate_and_reset(bool reset_ringbuf)
{
    if (NULL == sg_recorder) {
        return;
    }

    uint32_t new_seq = 0;
    if (sg_recorder->mutex) {
        tal_mutex_lock(sg_recorder->mutex);
        sg_recorder->reset_seq++;
        new_seq = sg_recorder->reset_seq;
        if (reset_ringbuf && sg_recorder->ringbuf) {
            tuya_ring_buff_reset(sg_recorder->ringbuf);
        }
        tal_mutex_unlock(sg_recorder->mutex);
    }

#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
    if (sg_recorder->encoder && sg_recorder->encoder_mutex) {
        tal_mutex_lock(sg_recorder->encoder_mutex);
        if ((int32_t)(new_seq - sg_recorder->encoder_reset_seq) > 0) {
            OPERATE_RET rt = OPRT_OK;
            TUYA_CALL_ERR_LOG(ai_audio_encoder_reset(sg_recorder->encoder));
            sg_recorder->encoder_reset_seq = new_seq;
        }
        tal_mutex_unlock(sg_recorder->encoder_mutex);
    }
#else
    (void)new_seq;
#endif
}

/**
@brief Check and send audio slice data if available
@param more_data Pointer to flag indicating if more data is available
@return OPERATE_RET Operation result
*/
static OPERATE_RET __audio_slice_check_and_send(bool *more_data)
{
    if (NULL == more_data) {
        return OPRT_INVALID_PARM;
    }

    *more_data = FALSE;

    if (sg_recorder->vad_flag == AI_AUDIO_VAD_START) {
        uint8_t *cache_data = NULL;
        uint32_t read_len   = 0;
        uint32_t slice_seq  = 0;

        tal_mutex_lock(sg_recorder->mutex);
        if (sg_recorder->enable && sg_recorder->wakeup_flag && (sg_recorder->vad_flag == AI_AUDIO_VAD_START)) {
            uint32_t len = tuya_ring_buff_used_size_get(sg_recorder->ringbuf);
            /* If cache is larger than slice size, read a slice and release lock before encoding/sending */
            if (len >= sg_recorder->slice_size) {
                cache_data = (uint8_t *)Malloc(sg_recorder->slice_size);
                if (NULL == cache_data) {
                    PR_ERR("malloc cache_data fail, size: %d", sg_recorder->slice_size);
                    tal_mutex_unlock(sg_recorder->mutex);
                    return OPRT_MALLOC_FAILED;
                }
                read_len  = tuya_ring_buff_read(sg_recorder->ringbuf, cache_data, sg_recorder->slice_size);
                slice_seq = sg_recorder->reset_seq;
            }
        }
        tal_mutex_unlock(sg_recorder->mutex);

        if (NULL != cache_data) {
#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
            if (NULL == sg_recorder->encoder) {
                PR_ERR("opus encoder is not initialized, drop %u bytes PCM", (unsigned int)read_len);
                Free(cache_data);
                *more_data = TRUE;
                return OPRT_RESOURCE_NOT_READY;
            }

            uint32_t  frame_pcm  = sg_recorder->opus_frame_pcm_bytes ? sg_recorder->opus_frame_pcm_bytes : 1280U;
            uint32_t  max_frames = (read_len / frame_pcm) + 1U;
            uint32_t  batch_cap  = max_frames * (uint32_t)sg_recorder->opus_frame_out_bytes;
            uint16_t  stack_lens[AI_AUDIO_OPUS_STACK_BATCH_FRAMES];
            uint16_t *heap_lens = NULL;
            AI_AUDIO_OPUS_BATCH_T batch;

            memset(&batch, 0, sizeof(batch));
            batch.frame_cap  = max_frames;
            batch.frame_lens = stack_lens;
            if (max_frames > AI_AUDIO_OPUS_STACK_BATCH_FRAMES) {
                heap_lens = (uint16_t *)Malloc(max_frames * sizeof(uint16_t));
                if (NULL == heap_lens) {
                    PR_ERR("malloc opus frame_lens fail, frames=%u", (unsigned int)max_frames);
                    Free(cache_data);
                    return OPRT_MALLOC_FAILED;
                }
                batch.frame_lens = heap_lens;
            }

            batch.buf_size = (batch_cap > 0U) ? batch_cap : 1500U;
            batch.buf      = (uint8_t *)Malloc(batch.buf_size);
            if (NULL == batch.buf) {
                PR_ERR("malloc opus batch buf fail, size=%u", (unsigned int)batch.buf_size);
                if (heap_lens) {
                    Free(heap_lens);
                }
                Free(cache_data);
                return OPRT_MALLOC_FAILED;
            }

            bool encoded_ok = FALSE;
            tal_mutex_lock(sg_recorder->encoder_mutex);
            int32_t seq_diff = (int32_t)(slice_seq - sg_recorder->encoder_reset_seq);
            if (seq_diff < 0) {
                /* A reset occurred after this slice was read; discard stale PCM. */
                encoded_ok = FALSE;
            } else {
                OPERATE_RET rt = OPRT_OK;
                if (seq_diff > 0) {
                    /* Catch up an in-flight reset that already bumped reset_seq on ringbuf. */
                    TUYA_CALL_ERR_LOG(ai_audio_encoder_reset(sg_recorder->encoder));
                    sg_recorder->encoder_reset_seq = slice_seq;
                }
                rt = ai_audio_encoder_encode(sg_recorder->encoder, cache_data, read_len, __audio_encoder_collect_cb,
                                             &batch);
                if (OPRT_OK == rt) {
                    encoded_ok = TRUE;
                } else {
                    PR_ERR("opus encode failed: %d", rt);
                }
            }
            tal_mutex_unlock(sg_recorder->encoder_mutex);
            Free(cache_data);
            cache_data = NULL;

            if (encoded_ok && (batch.frame_cnt > 0U) && sg_recorder->output_cb) {
                bool valid = FALSE;
                tal_mutex_lock(sg_recorder->mutex);
                valid = (sg_recorder->enable && sg_recorder->wakeup_flag &&
                         (sg_recorder->vad_flag == AI_AUDIO_VAD_START) && (sg_recorder->reset_seq == slice_seq));
                tal_mutex_unlock(sg_recorder->mutex);

                if (valid) {
                    uint32_t offset = 0;
                    for (uint32_t i = 0; i < batch.frame_cnt; i++) {
                        if (!sg_recorder->enable || !sg_recorder->wakeup_flag) {
                            break;
                        }
                        sg_recorder->output_cb(batch.buf + offset, batch.frame_lens[i]);
                        offset += batch.frame_lens[i];
                    }
                }
            }

            Free(batch.buf);
            if (heap_lens) {
                Free(heap_lens);
            }
#else
            if (sg_recorder->output_cb) {
                bool valid = FALSE;
                tal_mutex_lock(sg_recorder->mutex);
                valid = (sg_recorder->enable && sg_recorder->wakeup_flag &&
                         (sg_recorder->vad_flag == AI_AUDIO_VAD_START) && (sg_recorder->reset_seq == slice_seq));
                tal_mutex_unlock(sg_recorder->mutex);
                if (valid) {
                    sg_recorder->output_cb(cache_data, (uint16_t)read_len);
                }
            }
            Free(cache_data);
#endif
            *more_data = TRUE;
        }
    }

    return OPRT_OK;
}

/**
@brief Put audio frame data into ring buffer
@param type Audio frame format
@param status Audio status
@param data Pointer to audio data
@param data_len Audio data length
@return None
*/
static void __audio_frame_put(TDL_AUDIO_FRAME_FORMAT_E type, TDL_AUDIO_STATUS_E status, uint8_t *data,
                              uint32_t data_len)
{
    /* Microphone disabled? */
    if (sg_recorder == NULL || !sg_recorder->enable)
        return;

    if (sg_recorder->vad_mode == AI_AUDIO_VAD_MANUAL) {
        /* In manual mode, if has VAD flag, send audio data to cache */
        /* Why we need cache the data? It is because the audio data is from the CP1, by IPC sync message */
        /* In IPC sync operation, we cannot do anything which can cause block */
        if (sg_recorder->vad_flag == AI_AUDIO_VAD_START) {
            tal_mutex_lock(sg_recorder->mutex);
            tuya_ring_buff_write(sg_recorder->ringbuf, data, (uint16_t)data_len);
            tal_mutex_unlock(sg_recorder->mutex);
        } else {
            /* No VAD flag, ignore */
        }
    } else {
        /* In auto mode, cache the data to ring buffer */
        tal_mutex_lock(sg_recorder->mutex);
        uint32_t len            = tuya_ring_buff_used_size_get(sg_recorder->ringbuf);
        bool     active_capture = (sg_recorder->wakeup_flag && (sg_recorder->vad_flag == AI_AUDIO_VAD_START));
        uint32_t max_len        = active_capture
                                      ? ((sg_recorder->rb_size > data_len) ? (sg_recorder->rb_size - data_len) : 0U)
                                      : (uint32_t)(sg_recorder->vad_size - 1U);
        if (len >= max_len) {
            /* Keep a bounded pre-roll while idle, and only drop during active speech if full rb_size overflows. */
            uint32_t drop_len = (len - max_len) + data_len;
            if (drop_len > len) {
                drop_len = len;
            }
            if (active_capture) {
                PR_WARN("audio input ringbuf overflow, drop %u B (used=%u/%u)", (unsigned int)drop_len,
                        (unsigned int)len, (unsigned int)sg_recorder->rb_size);
            }
            tuya_ring_buff_discard(sg_recorder->ringbuf, drop_len);
        }
        tuya_ring_buff_write(sg_recorder->ringbuf, data, (uint16_t)data_len);
        tal_mutex_unlock(sg_recorder->mutex);
    }

    AI_NOTIFY_MIC_DATA_T mic_data;
    mic_data.data     = data;
    mic_data.data_len = data_len;
    ai_user_event_notify(AI_USER_EVT_MIC_DATA, (void *)&mic_data);

    return;
}

/**
@brief Update VAD flag and publish event if wake-up is active
@param flag VAD state flag
@return None
*/
static void __update_vad_flag(AI_AUDIO_VAD_STATE_E flag)
{
    PR_DEBUG("audio input -> vad stat change to flag %d", flag);
    if (flag == AI_AUDIO_VAD_STOP) {
        __audio_input_invalidate_and_reset(false);
    }
    if (sg_recorder->wakeup_flag) {
        tal_event_publish(EVENT_AUDIO_VAD, (void *)flag);
    }
}

/**
@brief Audio recording task function
@param arg Task argument (unused)
@return None
*/
static void __record_task(void *arg)
{
    bool more_data = false;

    while (sg_recorder->vad_task && tal_thread_get_state(sg_recorder->vad_task) == THREAD_STATE_RUNNING) {
        /* Microphone disabled or not wake-up, don't need to send VAD stat change */
        if (!sg_recorder->enable || !sg_recorder->wakeup_flag) {
            tal_system_sleep(AI_AUDIO_RECORD_IDLE_SLEEP_MS);
            continue;
        }

        __audio_slice_check_and_send(&more_data);

        /* Manual mode don't need send VAD stat change */
#if defined(ENABLE_COMP_AI_AUDIO_VAD) && (ENABLE_COMP_AI_AUDIO_VAD == 1)
        if (sg_recorder->vad_mode == AI_AUDIO_VAD_AUTO) {
            AI_AUDIO_VAD_STATE_E stat =
                (tkl_vad_get_status() == TKL_VAD_STATUS_SPEECH) ? AI_AUDIO_VAD_START : AI_AUDIO_VAD_STOP;
            if (stat != sg_recorder->vad_flag) {
                bool vad_resumed = false;
                if ((sg_recorder->vad_flag == AI_AUDIO_VAD_START) && (stat == AI_AUDIO_VAD_STOP)) {
                    /* Drain remaining buffered slices before closing the utterance. */
                    uint32_t max_drain =
                        (sg_recorder->slice_size > 0U) ? (sg_recorder->rb_size / sg_recorder->slice_size) : 0U;
                    for (uint32_t drain = 0; drain < max_drain; drain++) {
                        if (!sg_recorder->enable || !sg_recorder->wakeup_flag) {
                            break;
                        }
                        if (tkl_vad_get_status() == TKL_VAD_STATUS_SPEECH) {
                            vad_resumed = true;
                            break;
                        }
                        bool drain_more = false;
                        __audio_slice_check_and_send(&drain_more);
                        if (!drain_more) {
                            break;
                        }
                    }
                    if (!vad_resumed && (tkl_vad_get_status() == TKL_VAD_STATUS_SPEECH)) {
                        vad_resumed = true;
                    }
                }
                if (vad_resumed) {
                    continue;
                }
                bool                 should_update = false;
                AI_AUDIO_VAD_STATE_E prev_flag     = AI_AUDIO_VAD_STOP;
                tal_mutex_lock(sg_recorder->mutex);
                if (sg_recorder->enable && sg_recorder->wakeup_flag && (stat != sg_recorder->vad_flag)) {
                    prev_flag             = sg_recorder->vad_flag;
                    sg_recorder->vad_flag = stat;
                    should_update         = true;
                }
                tal_mutex_unlock(sg_recorder->mutex);
                if (should_update) {
                    PR_DEBUG("audio input -> wakup flag is %d, auto vad set from %d to %d!", sg_recorder->wakeup_flag,
                             prev_flag, stat);
                    __update_vad_flag(stat);
                }
            }
        }
#endif

        if (!more_data) {
            tal_system_sleep(AI_AUDIO_RECORD_POLL_SLEEP_MS);
        }
    }
}

/**
@brief Destroy audio recorder and free resources
@return None
*/
static void __audio_recorder_destroy(void)
{
    if (sg_recorder) {
#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
        if (sg_recorder->encoder) {
            ai_audio_encoder_destroy(sg_recorder->encoder);
            sg_recorder->encoder = NULL;
        }

        if (sg_recorder->encoder_mutex) {
            tal_mutex_release(sg_recorder->encoder_mutex);
        }
#endif

        if (sg_recorder->mutex) {
            tal_mutex_release(sg_recorder->mutex);
        }

        if (sg_recorder->ringbuf) {
            tuya_ring_buff_free(sg_recorder->ringbuf);
        }

        if (sg_recorder->task_exit_sem) {
            tal_semaphore_release(sg_recorder->task_exit_sem);
        }

        tal_free(sg_recorder);
        sg_recorder = NULL;
    }
}

/**
@brief Create and initialize audio recorder
@param cfg Audio input configuration
@param audio_info Audio information structure
@return Pointer to created recorder, NULL on failure
*/
static OPERATE_RET __audio_recorder_create(AI_AUDIO_INPUT_CFG_T *cfg, TDL_AUDIO_INFO_T *audio_info)
{
    TUYA_CHECK_NULL_RETURN(cfg, OPRT_INVALID_PARM);
    TUYA_CHECK_NULL_RETURN(audio_info, OPRT_INVALID_PARM);

    if (sg_recorder) {
        return OPRT_OK;
    }

    OPERATE_RET rt = OPRT_OK;
    TUYA_CHECK_NULL_RETURN(sg_recorder = tal_calloc(1, sizeof(AI_AUDIO_RECODER_T)), OPRT_MALLOC_FAILED);
    memset(sg_recorder, 0, sizeof(AI_AUDIO_RECODER_T));

    sg_recorder->output_cb   = cfg->output_cb;
    sg_recorder->wakeup_flag = FALSE;
    sg_recorder->vad_task    = NULL;
    sg_recorder->vad_mode    = cfg->vad_mode;

    uint32_t audio_1ms_size = audio_info->sample_rate * audio_info->sample_bits * audio_info->sample_ch_num / 8 / 1000;
    sg_recorder->vad_size   = (cfg->vad_active_ms + AI_AUDIO_VAD_PRE_ROLL_MS) * audio_1ms_size + 1;
    sg_recorder->slice_size = cfg->slice_ms * audio_1ms_size;

#if defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM == 1)
    uint32_t rb_size     = (cfg->vad_active_ms + AI_AUDIO_RECORD_RB_EXTRA_MS) * audio_1ms_size + 1;
    sg_recorder->rb_size = rb_size;
    TUYA_CALL_ERR_GOTO(tuya_ring_buff_create(rb_size, OVERFLOW_PSRAM_STOP_TYPE, &sg_recorder->ringbuf), __error);
#else
    uint32_t rb_size     = sg_recorder->vad_size;
    sg_recorder->rb_size = rb_size;
    TUYA_CALL_ERR_GOTO(tuya_ring_buff_create(rb_size, OVERFLOW_STOP_TYPE, &sg_recorder->ringbuf), __error);
#endif
    TUYA_CALL_ERR_GOTO(tal_mutex_create_init(&sg_recorder->mutex), __error);
    TUYA_CALL_ERR_GOTO(tal_semaphore_create_init(&sg_recorder->task_exit_sem, 0, 1), __error);
#if defined(ENABLE_COMP_AI_AUDIO_CODEC_OPUS) && (ENABLE_COMP_AI_AUDIO_CODEC_OPUS == 1)
    TUYA_CALL_ERR_GOTO(tal_mutex_create_init(&sg_recorder->encoder_mutex), __error);
    sg_recorder->opus_frame_pcm_bytes = audio_1ms_size * AI_AUDIO_OPUS_FRAME_MS;
    sg_recorder->opus_frame_out_bytes = (uint16_t)((AI_AUDIO_OPUS_BITRATE * AI_AUDIO_OPUS_FRAME_MS) / 8000U);
    AI_AUDIO_ENCODER_CFG_T enc_cfg    = {
           .sample_rate = audio_info->sample_rate,
           .channels    = audio_info->sample_ch_num,
           .bit_depth   = audio_info->sample_bits,
           .bitrate     = AI_AUDIO_OPUS_BITRATE,
           .frame_ms    = AI_AUDIO_OPUS_FRAME_MS,
           .vbr         = 0,
           .dtx         = 0,
           .complexity  = 0,
    };
    TUYA_CALL_ERR_GOTO(ai_audio_encoder_create(&enc_cfg, &sg_recorder->encoder), __error);
#endif
    PR_DEBUG("recorder vad mode %d", cfg->vad_mode);
    PR_DEBUG("recorder rb_size %u B, slice ms %d, vad active %d ms, vad off timeout %d", (unsigned int)rb_size,
             cfg->slice_ms, cfg->vad_active_ms, cfg->vad_off_ms);

    return OPRT_OK;

__error:
    __audio_recorder_destroy();

    return rt;
}

/**
@brief Start audio input
@return OPERATE_RET Operation result
*/
/* Invoked by the thread framework when __record_task actually exits. Posting here lets
   ai_audio_input_stop() block until the task has fully unwound, so the codec/pipeline is torn
   down only after the last mic read completes (no r_size=-3 read of a freed codec / crash). */
static void __record_task_exit(void)
{
    if (sg_recorder && sg_recorder->task_exit_sem) {
        tal_semaphore_post(sg_recorder->task_exit_sem);
    }
}

OPERATE_RET ai_audio_input_start(void)
{
    OPERATE_RET rt = OPRT_OK;

    TUYA_CHECK_NULL_RETURN(sg_recorder, OPRT_RESOURCE_NOT_READY);

    PR_NOTICE("audio input -> start! mode is %d, task is %p", sg_recorder->vad_mode, sg_recorder->vad_task);
    sg_recorder->enable = true;

    if (!sg_recorder->vad_task) {
        THREAD_CFG_T thrd_cfg = {
            .priority   = THREAD_PRIO_2,
            .stackDepth = AI_AUDIO_RECORD_STACK_SIZE,
            .thrdname   = "record_task",
        };
        rt = tal_thread_create_and_start(&sg_recorder->vad_task, NULL, __record_task_exit, __record_task, NULL,
                                         &thrd_cfg);
        if (OPRT_OK != rt) {
            PR_ERR("create record_task failed: %d (stack=%u)", rt, (unsigned int)AI_AUDIO_RECORD_STACK_SIZE);
            sg_recorder->vad_task = NULL;
            sg_recorder->enable   = false;
            return rt;
        }
    }

#if defined(ENABLE_COMP_AI_AUDIO_VAD) && (ENABLE_COMP_AI_AUDIO_VAD == 1)
    if (sg_recorder->vad_mode == AI_AUDIO_VAD_AUTO) {
        PR_DEBUG("need human voice detect, start __record_task");
        tkl_vad_start();
    }
#endif

    return OPRT_OK;
}

/**
@brief Stop audio input
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_input_stop(void)
{
    TUYA_CHECK_NULL_RETURN(sg_recorder, OPRT_RESOURCE_NOT_READY);

    PR_NOTICE("audio input -> stop! mode is %d, task is %p", sg_recorder->vad_mode, sg_recorder->vad_task);
    sg_recorder->enable = false;
#if defined(ENABLE_COMP_AI_AUDIO_VAD) && (ENABLE_COMP_AI_AUDIO_VAD == 1)
    if (sg_recorder->vad_mode == AI_AUDIO_VAD_AUTO) {
        /* Stop VAD detect */
        tkl_vad_stop();
    }
#endif

    if (sg_recorder->vad_task) {
        tal_thread_delete(sg_recorder->vad_task);
        /* tal_thread_delete is async; block until the record task's exit cb fires so the caller
           can tear down the codec/pipeline without racing an in-flight mic read (timeout guard). */
        if (sg_recorder->task_exit_sem) {
            tal_semaphore_wait(sg_recorder->task_exit_sem, 2000);
        }
        sg_recorder->vad_task = NULL;
    }

    __audio_input_invalidate_and_reset(false);

    return OPRT_OK;
}

/**
@brief Deinitialize the AI audio input module
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_input_deinit(void)
{
    OPERATE_RET rt = OPRT_OK;
    TUYA_CHECK_NULL_RETURN(sg_recorder, OPRT_OK);

    /* Stop (ai_audio_input_stop waits for the record task to fully exit via the exit-cb
       handshake, so the teardown below can't race an in-flight mic read). */
    TUYA_CALL_ERR_LOG(ai_audio_input_stop());

    /* Stop mic, speaker, audio AFE (AEC, NS, VAD) */
    TUYA_CALL_ERR_LOG(tdl_audio_close(sg_audio_hdl));

    /* Release resource */
    __audio_recorder_destroy();

    return rt;
}

OPERATE_RET ai_audio_input_reinit(void)
{
    /* Re-init from the cfg saved at the last ai_audio_input_init. Pairs with
       ai_audio_input_deinit as a suspend/resume: deinit stops mic + codec (tdl_audio_close)
       for low power, reinit restores capture on wake. */
    return ai_audio_input_init(&sg_input_cfg);
}

/**
@brief Initialize the AI audio input module
@param cfg Audio input configuration
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_input_init(AI_AUDIO_INPUT_CFG_T *cfg)
{
    OPERATE_RET      rt = OPRT_OK;
    TDL_AUDIO_INFO_T audio_info;
    bool             audio_opened = false;

    TUYA_CHECK_NULL_RETURN(cfg, OPRT_INVALID_PARM);

    sg_input_cfg = *cfg; // save for reinit (resume after a low-power deinit)

    TUYA_CALL_ERR_RETURN(tdl_audio_find(AUDIO_CODEC_NAME, &sg_audio_hdl));
    TUYA_CALL_ERR_RETURN(tdl_audio_get_info(sg_audio_hdl, &audio_info));

    PR_DEBUG("sample %d, databits %d, channel %d", audio_info.sample_rate, audio_info.sample_bits,
             audio_info.sample_ch_num);

    TUYA_CALL_ERR_RETURN(__audio_recorder_create(cfg, &audio_info));

    TUYA_CALL_ERR_GOTO(tdl_audio_open(sg_audio_hdl, __audio_frame_put), __error);
    audio_opened = true;

#if defined(ENABLE_COMP_AI_AUDIO_VAD) && (ENABLE_COMP_AI_AUDIO_VAD == 1)
    TKL_VAD_CONFIG_T vad_cfg = {0};
    memset(&vad_cfg, 0, sizeof(TKL_VAD_CONFIG_T));
    vad_cfg.sample_rate       = audio_info.sample_rate;
    vad_cfg.channel_num       = audio_info.sample_ch_num;
    vad_cfg.speech_min_ms     = cfg->vad_active_ms;
    vad_cfg.noise_min_ms      = cfg->vad_off_ms;
    vad_cfg.frame_duration_ms = 10;
    vad_cfg.scale             = 1.0f;
    TUYA_CALL_ERR_GOTO(tkl_vad_init(&vad_cfg), __error);
#endif

    TUYA_CALL_ERR_GOTO(ai_audio_input_start(), __error);

    return OPRT_OK;

__error:
    if (audio_opened) {
        tdl_audio_close(sg_audio_hdl);
    }
    __audio_recorder_destroy();
    return rt;
}

/**
@brief Set wake-up mode (VAD mode)
@param mode VAD mode (manual or auto)
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_input_wakeup_mode_set(AI_AUDIO_VAD_MODE_E mode)
{
    OPERATE_RET rt = OPRT_OK;

    TUYA_CHECK_NULL_RETURN(sg_recorder, OPRT_RESOURCE_NOT_READY);

    PR_NOTICE("audio input -> wakeup mode set from %d to %d!", sg_recorder->vad_mode, mode);
    if (mode != sg_recorder->vad_mode) {
        TUYA_CALL_ERR_LOG(ai_audio_input_stop());
        sg_recorder->vad_mode = mode;
        TUYA_CALL_ERR_LOG(ai_audio_input_start());
    }

    return rt;
}

/**
@brief Reset audio input ring buffer and VAD state
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_input_reset(void)
{
    TUYA_CHECK_NULL_RETURN(sg_recorder, OPRT_RESOURCE_NOT_READY);

    PR_NOTICE("audio input -> reset ringbuf!");

    __audio_input_invalidate_and_reset(true);
    // sg_recorder->vad_flag = AI_AUDIO_VAD_STOP;

#if defined(ENABLE_COMP_AI_AUDIO_VAD) && (ENABLE_COMP_AI_AUDIO_VAD == 1)
    if (AI_AUDIO_VAD_AUTO == sg_recorder->vad_mode) {
        PR_NOTICE("audio input -> vad stop!");
        tkl_vad_stop();
        tkl_vad_start();
        PR_NOTICE("audio input -> vad start!");
    }
#endif

    return OPRT_OK;
}

/**
@brief Set wake-up state
@param is_wakeup Wake-up flag
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_audio_input_wakeup_set(bool is_wakeup)
{
    OPERATE_RET rt = OPRT_OK;

    TUYA_CHECK_NULL_RETURN(sg_recorder, OPRT_RESOURCE_NOT_READY);

    /* Only manual mode support set VAD flag */
    /* Auto mode will update by audio VAD detect */
    if (sg_recorder->wakeup_flag != is_wakeup) {
        PR_NOTICE("audio input -> mode is %d, wakeup set to %d, vad flag is %d!", sg_recorder->vad_mode, is_wakeup,
                  sg_recorder->vad_flag);
        sg_recorder->wakeup_flag = is_wakeup;
        if (sg_recorder->vad_mode == AI_AUDIO_VAD_MANUAL) {
            tal_mutex_lock(sg_recorder->mutex);
            sg_recorder->vad_flag = is_wakeup ? AI_AUDIO_VAD_START : AI_AUDIO_VAD_STOP;
            tal_mutex_unlock(sg_recorder->mutex);
            __update_vad_flag(sg_recorder->vad_flag);
        } else if (!is_wakeup) {
            tal_mutex_lock(sg_recorder->mutex);
            sg_recorder->vad_flag = AI_AUDIO_VAD_STOP;
            tal_mutex_unlock(sg_recorder->mutex);
            __audio_input_invalidate_and_reset(false);
        }
    }

    return rt;
}
