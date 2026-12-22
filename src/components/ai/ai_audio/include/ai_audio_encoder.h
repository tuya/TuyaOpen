/**
 * @file ai_audio_encoder.h
 * @brief Uplink audio encoder interface for AI audio input.
 *
 * This header declares the audio encoder abstraction used by ai_audio_input to
 * compress captured PCM frames (for example into raw CBR Opus packets) before
 * handing them to the AI uplink pipeline.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 *
 */

#ifndef __AI_AUDIO_ENCODER_H__
#define __AI_AUDIO_ENCODER_H__

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/***********************************************************
************************macro define************************
***********************************************************/
#ifndef AI_AUDIO_OPUS_FRAME_MS
#define AI_AUDIO_OPUS_FRAME_MS (40U)
#endif

#ifndef AI_AUDIO_OPUS_BITRATE
#define AI_AUDIO_OPUS_BITRATE (16000U)
#endif

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef void *AI_AUDIO_ENCODER_HANDLE_T;

typedef int (*AI_AUDIO_ENCODER_OUT_CB)(uint8_t *data, uint16_t len, void *user_data);

typedef struct {
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bit_depth;
    uint32_t bitrate;
    uint16_t frame_ms;
    uint8_t  vbr;
    uint8_t  dtx;
    uint8_t  complexity;
} AI_AUDIO_ENCODER_CFG_T;

/***********************************************************
********************function declaration********************
***********************************************************/
/**
 * @brief Create and initialize an uplink audio encoder instance.
 *
 * @param[in]  cfg     Encoder configuration (sample rate, channels, bitrate, etc.)
 * @param[out] handle  Output encoder handle
 * @return OPRT_OK on success, error code otherwise
 */
OPERATE_RET ai_audio_encoder_create(const AI_AUDIO_ENCODER_CFG_T *cfg, AI_AUDIO_ENCODER_HANDLE_T *handle);

/**
 * @brief Feed PCM data into the encoder and emit encoded frames via callback.
 *
 * @param[in] handle     Encoder handle
 * @param[in] pcm        Input PCM buffer (16-bit little-endian)
 * @param[in] pcm_len    Input PCM length in bytes
 * @param[in] cb         Callback invoked for each encoded frame
 * @param[in] user_data  Opaque pointer passed to callback
 * @return OPRT_OK on success, error code otherwise
 */
OPERATE_RET ai_audio_encoder_encode(AI_AUDIO_ENCODER_HANDLE_T handle, const uint8_t *pcm, uint32_t pcm_len,
                                    AI_AUDIO_ENCODER_OUT_CB cb, void *user_data);

/**
 * @brief Reset buffered partial PCM and internal encoder state between turns.
 *
 * @param[in] handle  Encoder handle
 * @return OPRT_OK on success, error code otherwise
 */
OPERATE_RET ai_audio_encoder_reset(AI_AUDIO_ENCODER_HANDLE_T handle);

/**
 * @brief Destroy an encoder instance and free all associated memory.
 *
 * @param[in] handle  Encoder handle
 * @return OPRT_OK on success, error code otherwise
 */
OPERATE_RET ai_audio_encoder_destroy(AI_AUDIO_ENCODER_HANDLE_T handle);

#ifdef __cplusplus
}
#endif

#endif /* __AI_AUDIO_ENCODER_H__ */
