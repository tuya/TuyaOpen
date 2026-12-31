/**
 * @file ai_audio_encoder_opus.c
 * @brief Raw CBR Opus uplink audio encoder for AI audio input.
 *
 * Encodes captured 16-bit mono PCM audio into fixed-duration raw Opus frames
 * (default 40 ms CBR @ 16 kbps, 80 bytes per frame) matching the parameters
 * declared by tuya_ai_protocol.c for AI_AUDIO_CONTAINER_RAW uplink streams.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 *
 */

#include <string.h>

#include "tuya_cloud_types.h"
#include "tal_api.h"
#include "ai_audio_encoder.h"
#include "opus.h"

/***********************************************************
************************macro define************************
***********************************************************/
#define OPUS_ENCODE_MAX_PACKET (1500U)
#define OPUS_SRAM_HEADROOM_MIN (64U * 1024U)

#define OPUS_CTL_CHECK(codec, ...)                                                                                     \
    do {                                                                                                               \
        int __ctl_err = opus_encoder_ctl((codec), __VA_ARGS__);                                                        \
        if (__ctl_err != OPUS_OK) {                                                                                    \
            PR_ERR("opus_encoder_ctl(" #__VA_ARGS__ ") failed: %s (%d)", opus_strerror(__ctl_err), __ctl_err);         \
            rt = OPRT_COM_ERROR;                                                                                       \
            goto FAILURE_EXIT;                                                                                         \
        }                                                                                                              \
    } while (0)

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef struct {
    OpusEncoder *codec;
    uint32_t     frame_samples;
    uint32_t     buf_offset;
    opus_int16  *in_buf;
    uint32_t     in_buf_size;
    uint8_t     *out_buf;
    uint32_t     out_buf_size;
    uint16_t     expected_cbr_bytes;
    bool         use_psram;
} AI_AUDIO_OPUS_CTX_T;

/***********************************************************
***********************function define**********************
***********************************************************/
static void *__enc_buf_malloc(size_t size, bool use_psram)
{
#if defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM == 1)
    if (use_psram) {
        return tal_psram_malloc(size);
    }
#else
    (void)use_psram;
#endif
    return tal_malloc(size);
}

static void __enc_buf_free(void *ptr, bool use_psram)
{
    if (NULL == ptr) {
        return;
    }
#if defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM == 1)
    if (use_psram) {
        tal_psram_free(ptr);
        return;
    }
#else
    (void)use_psram;
#endif
    tal_free(ptr);
}

static int __frame_ms_to_opus_duration(uint16_t frame_ms)
{
    switch (frame_ms) {
    case 10:
        return OPUS_FRAMESIZE_10_MS;
    case 20:
        return OPUS_FRAMESIZE_20_MS;
    case 40:
        return OPUS_FRAMESIZE_40_MS;
    case 60:
        return OPUS_FRAMESIZE_60_MS;
    default:
        return -1;
    }
}

static opus_int32 __select_bandwidth(uint32_t sample_rate, uint32_t bitrate)
{
    opus_int32 max_bw = OPUS_BANDWIDTH_FULLBAND;
    opus_int32 bw     = OPUS_BANDWIDTH_FULLBAND;

    if (sample_rate <= 8000U) {
        max_bw = OPUS_BANDWIDTH_NARROWBAND;
    } else if (sample_rate <= 12000U) {
        max_bw = OPUS_BANDWIDTH_MEDIUMBAND;
    } else if (sample_rate <= 16000U) {
        max_bw = OPUS_BANDWIDTH_WIDEBAND;
    }

    if (bitrate <= 16000U) {
        bw = OPUS_BANDWIDTH_MEDIUMBAND;
    } else if (bitrate <= 32000U) {
        bw = OPUS_BANDWIDTH_WIDEBAND;
    } else {
        bw = OPUS_BANDWIDTH_FULLBAND;
    }

    return (bw > max_bw) ? max_bw : bw;
}

OPERATE_RET ai_audio_encoder_create(const AI_AUDIO_ENCODER_CFG_T *cfg, AI_AUDIO_ENCODER_HANDLE_T *handle)
{
    OPERATE_RET          rt                 = OPRT_OK;
    AI_AUDIO_OPUS_CTX_T *ctx                = NULL;
    uint16_t             frame_ms           = 0;
    int                  variable_duration  = 0;
    int                  encoder_size       = 0;
    int                  err                = 0;
    uint32_t             bitrate            = 0;
    uint16_t             expected_cbr_bytes = 0;
    opus_int32           bw                 = 0;
    opus_int32           complexity         = 0;

    if (NULL == cfg || NULL == handle) {
        return OPRT_INVALID_PARM;
    }
    *handle = NULL;

    if (cfg->channels != 1U) {
        PR_ERR("opus encoder supports only 1 channel (got %u)", (unsigned int)cfg->channels);
        return OPRT_INVALID_PARM;
    }

    if (cfg->sample_rate != 8000U && cfg->sample_rate != 12000U && cfg->sample_rate != 16000U &&
        cfg->sample_rate != 24000U && cfg->sample_rate != 48000U) {
        PR_ERR("opus encoder unsupported sample rate: %u", (unsigned int)cfg->sample_rate);
        return OPRT_INVALID_PARM;
    }

    if (cfg->bit_depth != 16U) {
        PR_ERR("opus encoder supports only 16-bit PCM (got %u)", (unsigned int)cfg->bit_depth);
        return OPRT_INVALID_PARM;
    }

    frame_ms          = (cfg->frame_ms > 0U) ? cfg->frame_ms : AI_AUDIO_OPUS_FRAME_MS;
    variable_duration = __frame_ms_to_opus_duration(frame_ms);
    if (variable_duration < 0) {
        PR_ERR("opus encoder unsupported frame_ms: %u", (unsigned int)frame_ms);
        return OPRT_INVALID_PARM;
    }

    bitrate = (cfg->bitrate > 0U) ? cfg->bitrate : AI_AUDIO_OPUS_BITRATE;
    if (!cfg->vbr) {
        uint64_t bits_per_frame = (uint64_t)bitrate * (uint64_t)frame_ms;
        if ((bits_per_frame == 0U) || ((bits_per_frame % 8000U) != 0U) ||
            ((bits_per_frame / 8000U) > OPUS_ENCODE_MAX_PACKET)) {
            PR_ERR("opus CBR bitrate (%u bps) and frame_ms (%u ms) do not yield an exact byte frame",
                   (unsigned int)bitrate, (unsigned int)frame_ms);
            return OPRT_INVALID_PARM;
        }
        if (!cfg->dtx) {
            expected_cbr_bytes = (uint16_t)(bits_per_frame / 8000U);
        }
    }

    ctx = (AI_AUDIO_OPUS_CTX_T *)tal_malloc(sizeof(AI_AUDIO_OPUS_CTX_T));
    if (NULL == ctx) {
        PR_ERR("malloc opus encoder context failed");
        return OPRT_MALLOC_FAILED;
    }
    memset(ctx, 0, sizeof(AI_AUDIO_OPUS_CTX_T));

    encoder_size = opus_encoder_get_size((int)cfg->channels);
    if (encoder_size <= 0) {
        PR_ERR("invalid opus encoder size: %d", encoder_size);
        rt = OPRT_COM_ERROR;
        goto FAILURE_EXIT;
    }

    ctx->frame_samples = (cfg->sample_rate / 1000U) * (uint32_t)frame_ms;
    ctx->in_buf_size   = ctx->frame_samples * (uint32_t)cfg->channels * sizeof(opus_int16);
    ctx->out_buf_size  = OPUS_ENCODE_MAX_PACKET;

#if defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM == 1)
    /* Prefer internal SRAM when ample headroom exists to avoid PSRAM cache stalls during encoding. */
    uint32_t total_enc_bytes = (uint32_t)encoder_size + ctx->in_buf_size + ctx->out_buf_size;
    uint32_t free_sram       = (uint32_t)tal_system_get_free_heap_size();
    ctx->use_psram           = (free_sram < (total_enc_bytes + OPUS_SRAM_HEADROOM_MIN));
#else
    ctx->use_psram = false;
#endif

    ctx->codec = (OpusEncoder *)__enc_buf_malloc((size_t)encoder_size, ctx->use_psram);
    if (NULL == ctx->codec) {
        PR_ERR("malloc opus encoder state failed (%d bytes)", encoder_size);
        rt = OPRT_MALLOC_FAILED;
        goto FAILURE_EXIT;
    }

    err = opus_encoder_init(ctx->codec, (opus_int32)cfg->sample_rate, (int)cfg->channels, OPUS_APPLICATION_VOIP);
    if (err != OPUS_OK) {
        PR_ERR("opus_encoder_init failed: %s (%d)", opus_strerror(err), err);
        rt = OPRT_COM_ERROR;
        goto FAILURE_EXIT;
    }

    bw         = __select_bandwidth(cfg->sample_rate, bitrate);
    complexity = (cfg->complexity <= 10U) ? (opus_int32)cfg->complexity : 10;

    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_BITRATE((opus_int32)bitrate));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_BANDWIDTH(bw));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_VBR(cfg->vbr ? 1 : 0));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_VBR_CONSTRAINT(0));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_COMPLEXITY(complexity));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_INBAND_FEC(0));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_FORCE_CHANNELS(1));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_DTX(cfg->dtx ? 1 : 0));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_PACKET_LOSS_PERC(0));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_LSB_DEPTH(16));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_PREDICTION_DISABLED(1));
    OPUS_CTL_CHECK(ctx->codec, OPUS_SET_EXPERT_FRAME_DURATION(variable_duration));

    ctx->expected_cbr_bytes = expected_cbr_bytes;
    ctx->in_buf             = (opus_int16 *)__enc_buf_malloc(ctx->in_buf_size, ctx->use_psram);
    if (NULL == ctx->in_buf) {
        PR_ERR("malloc opus input buffer failed (%u bytes)", (unsigned int)ctx->in_buf_size);
        rt = OPRT_MALLOC_FAILED;
        goto FAILURE_EXIT;
    }

    ctx->out_buf = (uint8_t *)__enc_buf_malloc(ctx->out_buf_size, ctx->use_psram);
    if (NULL == ctx->out_buf) {
        PR_ERR("malloc opus output buffer failed (%u bytes)", (unsigned int)ctx->out_buf_size);
        rt = OPRT_MALLOC_FAILED;
        goto FAILURE_EXIT;
    }

    PR_NOTICE("opus uplink encoder ready: %u Hz %u ch %u bps %u ms %s (%u B/frame) complexity=%d state=%dB mem=%s",
              (unsigned int)cfg->sample_rate, (unsigned int)cfg->channels, (unsigned int)bitrate,
              (unsigned int)frame_ms, cfg->vbr ? "VBR" : "CBR", (unsigned int)ctx->expected_cbr_bytes, (int)complexity,
              encoder_size, ctx->use_psram ? "PSRAM" : "SRAM");

    *handle = (AI_AUDIO_ENCODER_HANDLE_T)ctx;
    return OPRT_OK;

FAILURE_EXIT:
    ai_audio_encoder_destroy((AI_AUDIO_ENCODER_HANDLE_T)ctx);
    return rt;
}

OPERATE_RET ai_audio_encoder_encode(AI_AUDIO_ENCODER_HANDLE_T handle, const uint8_t *pcm, uint32_t pcm_len,
                                    AI_AUDIO_ENCODER_OUT_CB cb, void *user_data)
{
    AI_AUDIO_OPUS_CTX_T *ctx = (AI_AUDIO_OPUS_CTX_T *)handle;

    if (NULL == ctx || NULL == ctx->codec || NULL == pcm || NULL == cb) {
        return OPRT_INVALID_PARM;
    }

    while (pcm_len > 0U) {
        uint32_t remain    = ctx->in_buf_size - ctx->buf_offset;
        uint32_t copy_size = (pcm_len < remain) ? pcm_len : remain;

        memcpy(((uint8_t *)ctx->in_buf) + ctx->buf_offset, pcm, copy_size);
        ctx->buf_offset += copy_size;
        pcm += copy_size;
        pcm_len -= copy_size;

        if (ctx->buf_offset < ctx->in_buf_size) {
            break;
        }

        opus_int32 encoded_len =
            opus_encode(ctx->codec, ctx->in_buf, (int)ctx->frame_samples, ctx->out_buf, (opus_int32)ctx->out_buf_size);
        ctx->buf_offset = 0U;

        if (encoded_len < 0) {
            PR_ERR("opus_encode failed: %s (%d)", opus_strerror((int)encoded_len), (int)encoded_len);
            return OPRT_COM_ERROR;
        }
        if (encoded_len == 0) {
            continue;
        }
        if ((ctx->expected_cbr_bytes > 0U) && ((uint32_t)encoded_len != (uint32_t)ctx->expected_cbr_bytes)) {
            PR_ERR("opus CBR frame size mismatch: got %d expected %u", (int)encoded_len,
                   (unsigned int)ctx->expected_cbr_bytes);
            return OPRT_COM_ERROR;
        }

        int cb_ret = cb(ctx->out_buf, (uint16_t)encoded_len, user_data);
        if (cb_ret != OPRT_OK) {
            return cb_ret;
        }
    }

    return OPRT_OK;
}

OPERATE_RET ai_audio_encoder_reset(AI_AUDIO_ENCODER_HANDLE_T handle)
{
    AI_AUDIO_OPUS_CTX_T *ctx = (AI_AUDIO_OPUS_CTX_T *)handle;
    int                  err = OPUS_OK;

    if (NULL == ctx || NULL == ctx->codec) {
        return OPRT_INVALID_PARM;
    }

    ctx->buf_offset = 0U;
    err             = opus_encoder_ctl(ctx->codec, OPUS_RESET_STATE);
    if (err != OPUS_OK) {
        PR_ERR("opus_encoder_ctl(OPUS_RESET_STATE) failed: %s (%d)", opus_strerror(err), err);
        return OPRT_COM_ERROR;
    }
    return OPRT_OK;
}

OPERATE_RET ai_audio_encoder_destroy(AI_AUDIO_ENCODER_HANDLE_T handle)
{
    AI_AUDIO_OPUS_CTX_T *ctx = (AI_AUDIO_OPUS_CTX_T *)handle;

    if (NULL == ctx) {
        return OPRT_OK;
    }

    __enc_buf_free(ctx->in_buf, ctx->use_psram);
    ctx->in_buf = NULL;

    __enc_buf_free(ctx->out_buf, ctx->use_psram);
    ctx->out_buf = NULL;

    __enc_buf_free(ctx->codec, ctx->use_psram);
    ctx->codec = NULL;

    tal_free(ctx);
    return OPRT_OK;
}
