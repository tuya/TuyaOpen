#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tuya_ai_encoder.h"
#include "tuya_ai_encoder_opus.h"
#include "tuya_error_code.h"

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "%s:%d: check failed: %s\n",                       \
                    __FILE__, __LINE__, #condition);                            \
            return 1;                                                           \
        }                                                                       \
    } while (0)

typedef struct {
    unsigned int callbacks;
    int fail_after;
    int fail_rt;
    unsigned int packet_bytes;
} OUTPUT_CTX_T;

void *tal_malloc(size_t size)
{
    return malloc(size);
}

void *tal_calloc(size_t count, size_t size)
{
    return calloc(count, size);
}

void tal_free(void *ptr)
{
    free(ptr);
}

static OPERATE_RET output_cb(AI_AUDIO_CODEC_TYPE codec_type, UCHAR_T *data,
                             UINT_T len, void *usr_data)
{
    OUTPUT_CTX_T *ctx = (OUTPUT_CTX_T *)usr_data;

    CHECK(codec_type == AUDIO_CODEC_OPUS);
    CHECK(data != NULL);
    CHECK(len > 0U);
    CHECK(len <= 1500U);

    ctx->callbacks++;
    ctx->packet_bytes += len;
    if (ctx->fail_after >= 0 && ctx->callbacks > (unsigned int)ctx->fail_after) {
        return ctx->fail_rt;
    }
    return OPRT_OK;
}

static TUYA_AI_ENCODER_INFO_T make_info(uint32_t sample_rate, uint8_t channels,
                                        uint16_t frame_size)
{
    TUYA_AI_ENCODER_INFO_T info = {
        .encode_type = AUDIO_CODEC_OPUS,
        .sample_rate = sample_rate,
        .channels = channels,
        .bits_per_sample = 16U,
        .frame_size = frame_size,
        .bitrate = 16000U,
        .vbr = 0U,
        .dtx = 0U,
        .complexity = 0U,
    };
    return info;
}

static int create_encoder(AI_ENCODE_HANDLE_T *handle, uint32_t sample_rate,
                          uint16_t frame_size)
{
    TUYA_AI_ENCODER_INFO_T info = make_info(sample_rate, 1U, frame_size);
    return g_tuya_ai_encoder_opus.create(handle, &info);
}

static int test_argument_validation(void)
{
    AI_ENCODE_HANDLE_T handle = NULL;
    TUYA_AI_ENCODER_INFO_T info = make_info(16000U, 1U, 640U);

    CHECK(g_tuya_ai_encoder_opus.create(NULL, &info) == OPRT_INVALID_PARM);
    CHECK(g_tuya_ai_encoder_opus.create(&handle, NULL) == OPRT_INVALID_PARM);
    CHECK(g_tuya_ai_encoder_opus.destroy(NULL) == OPRT_INVALID_PARM);
    CHECK(g_tuya_ai_encoder_opus.encode(NULL, (UCHAR_T *)"x", 1U,
                                        output_cb, NULL) == OPRT_INVALID_PARM);

    info = make_info(32000U, 1U, 640U);
    CHECK(g_tuya_ai_encoder_opus.create(&handle, &info) == OPRT_INVALID_PARM);
    info = make_info(16000U, 2U, 640U);
    CHECK(g_tuya_ai_encoder_opus.create(&handle, &info) == OPRT_INVALID_PARM);
    info = make_info(16000U, 1U, 1280U);
    CHECK(g_tuya_ai_encoder_opus.create(&handle, &info) == OPRT_INVALID_PARM);
    info = make_info(16000U, 1U, 640U);
    info.bits_per_sample = 24U;
    CHECK(g_tuya_ai_encoder_opus.create(&handle, &info) == OPRT_INVALID_PARM);
    return 0;
}

static int test_supported_rates_and_frames(void)
{
    static const uint32_t rates[] = {8000U, 12000U, 16000U, 24000U, 48000U};
    static const uint16_t frame_ms[] = {10U, 20U, 40U, 60U};

    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
        for (size_t f = 0; f < sizeof(frame_ms) / sizeof(frame_ms[0]); f++) {
            AI_ENCODE_HANDLE_T handle = NULL;
            OUTPUT_CTX_T out = {.fail_after = -1};
            UINT_T frame_size = rates[r] / 1000U * frame_ms[f];
            UINT_T in_len = frame_size * sizeof(int16_t);
            int16_t *pcm = (int16_t *)calloc(frame_size, sizeof(int16_t));

            CHECK(pcm != NULL);
            CHECK(create_encoder(&handle, rates[r], (uint16_t)frame_size) == OPRT_OK);
            CHECK(g_tuya_ai_encoder_opus.encode(handle, (UCHAR_T *)pcm, in_len,
                                                output_cb, &out) == OPRT_OK);
            CHECK(out.callbacks == 1U);
            CHECK(g_tuya_ai_encoder_opus.destroy(handle) == OPRT_OK);
            free(pcm);
        }
    }
    return 0;
}

static int test_default_frame_and_partial_accumulation(void)
{
    AI_ENCODE_HANDLE_T handle = NULL;
    OUTPUT_CTX_T out = {.fail_after = -1};
    uint8_t pcm[640U * sizeof(int16_t)] = {0};

    CHECK(create_encoder(&handle, 16000U, 0U) == OPRT_OK);
    CHECK(g_tuya_ai_encoder_opus.encode(handle, pcm, 1000U,
                                        output_cb, &out) == OPRT_OK);
    CHECK(out.callbacks == 0U);
    CHECK(g_tuya_ai_encoder_opus.encode(handle, pcm + 1000U, sizeof(pcm) - 1000U,
                                        output_cb, &out) == OPRT_OK);
    CHECK(out.callbacks == 1U);
    CHECK(g_tuya_ai_encoder_opus.destroy(handle) == OPRT_OK);
    return 0;
}

static int test_80ms_slice_splits_into_two_packets(void)
{
    AI_ENCODE_HANDLE_T handle = NULL;
    OUTPUT_CTX_T out = {.fail_after = -1};
    uint8_t pcm[1280U * sizeof(int16_t)] = {0};

    CHECK(create_encoder(&handle, 16000U, 640U) == OPRT_OK);
    CHECK(g_tuya_ai_encoder_opus.encode(handle, pcm, sizeof(pcm),
                                        output_cb, &out) == OPRT_OK);
    CHECK(out.callbacks == 2U);
    CHECK(g_tuya_ai_encoder_opus.destroy(handle) == OPRT_OK);
    return 0;
}

static int test_callback_failure_is_propagated(void)
{
    AI_ENCODE_HANDLE_T handle = NULL;
    OUTPUT_CTX_T out = {
        .fail_after = 0,
        .fail_rt = OPRT_COM_ERROR,
    };
    uint8_t pcm[640U * sizeof(int16_t)] = {0};

    CHECK(create_encoder(&handle, 16000U, 640U) == OPRT_OK);
    CHECK(g_tuya_ai_encoder_opus.encode(handle, pcm, sizeof(pcm),
                                        output_cb, &out) == OPRT_COM_ERROR);
    CHECK(out.callbacks == 1U);
    CHECK(out.packet_bytes == 80U);

    out.fail_after = -1;
    out.callbacks = 0U;
    CHECK(g_tuya_ai_encoder_opus.encode(handle, pcm, sizeof(pcm),
                                        output_cb, &out) == OPRT_OK);
    CHECK(out.callbacks == 1U);
    CHECK(g_tuya_ai_encoder_opus.destroy(handle) == OPRT_OK);
    return 0;
}

int main(void)
{
    CHECK(g_tuya_ai_encoder_opus.codec_type == AUDIO_CODEC_OPUS);
    CHECK(strcmp(g_tuya_ai_encoder_opus.name, "opus") == 0);
    CHECK(test_argument_validation() == 0);
    CHECK(test_supported_rates_and_frames() == 0);
    CHECK(test_default_frame_and_partial_accumulation() == 0);
    CHECK(test_80ms_slice_splits_into_two_packets() == 0);
    CHECK(test_callback_failure_is_propagated() == 0);
    puts("PASS: Opus encoder adapter host tests");
    return 0;
}
