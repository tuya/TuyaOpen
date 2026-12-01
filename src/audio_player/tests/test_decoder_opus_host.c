#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "decoder_cfg.h"
#include "opus/opus.h"
#include "tuya_error_code.h"

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "%s:%d: check failed: %s\n",                       \
                    __FILE__, __LINE__, #condition);                            \
            return 1;                                                           \
        }                                                                       \
    } while (0)

#define SAMPLE_RATE 16000
#define FRAME_SAMPLES 640
#define FRAME_BYTES 80

extern DECODER_T g_decoder_opus;
extern OPERATE_RET decoder_opus_set_frame_size(int frame_size_bytes);

void *tal_malloc(size_t size)
{
    return malloc(size);
}

void tal_free(void *ptr)
{
    free(ptr);
}

static int encode_frame(OpusEncoder *encoder, int16_t *pcm,
                        uint8_t *packet, int packet_size)
{
    for (size_t i = 0; i < FRAME_SAMPLES; i++) {
        pcm[i] = (int16_t)(((i * 257U) & 0x7fffU) - 16384);
    }
    return opus_encode(encoder, pcm, FRAME_SAMPLES, packet, packet_size);
}

static int test_registration_and_validation(void)
{
    void *decoder = NULL;

    CHECK(g_decoder_opus.start != NULL);
    CHECK(g_decoder_opus.stop != NULL);
    CHECK(g_decoder_opus.process != NULL);
    CHECK(decoder_opus_set_frame_size(0) == OPRT_INVALID_PARM);
    CHECK(decoder_opus_set_frame_size(FRAME_BYTES) == OPRT_OK);
    CHECK(g_decoder_opus.start(&decoder) == OPRT_OK);
    CHECK(decoder != NULL);

    uint8_t output[4096];
    DECODER_OUTPUT_T decoded;
    CHECK(g_decoder_opus.process(NULL, NULL, 0, output, sizeof(output), &decoded) == -1);
    CHECK(g_decoder_opus.process(decoder, NULL, 0, output, sizeof(output), &decoded) == -1);
    CHECK(g_decoder_opus.stop(decoder) == OPRT_OK);
    CHECK(g_decoder_opus.stop(NULL) == OPRT_INVALID_PARM);
    return 0;
}

static int test_decode_frames(void)
{
    int error = OPUS_OK;
    OpusEncoder *encoder = opus_encoder_create(
        SAMPLE_RATE, 1, OPUS_APPLICATION_VOIP, &error);
    CHECK(encoder != NULL);
    CHECK(error == OPUS_OK);
    CHECK(opus_encoder_ctl(encoder, OPUS_SET_BITRATE(16000)) == OPUS_OK);
    CHECK(opus_encoder_ctl(encoder, OPUS_SET_VBR(0)) == OPUS_OK);
    CHECK(opus_encoder_ctl(encoder, OPUS_SET_COMPLEXITY(0)) == OPUS_OK);

    int16_t pcm[FRAME_SAMPLES];
    uint8_t packets[3][FRAME_BYTES];
    for (size_t i = 0; i < 3; i++) {
        int encoded = encode_frame(encoder, pcm, packets[i], sizeof(packets[i]));
        CHECK(encoded == FRAME_BYTES);
    }

    void *decoder = NULL;
    CHECK(decoder_opus_set_frame_size(FRAME_BYTES) == OPRT_OK);
    CHECK(g_decoder_opus.start(&decoder) == OPRT_OK);

    uint8_t output[4096];
    DECODER_OUTPUT_T decoded;
    CHECK(g_decoder_opus.process(decoder, packets[0], FRAME_BYTES,
                                 output, sizeof(output), &decoded) == 0);
    CHECK(decoded.sample == SAMPLE_RATE);
    CHECK(decoded.samples == FRAME_SAMPLES);
    CHECK(decoded.channel == 1U);
    CHECK(decoded.datebits == 16U);
    CHECK(decoded.used_size == FRAME_SAMPLES * sizeof(int16_t));

    CHECK(g_decoder_opus.process(decoder, packets[1], FRAME_BYTES / 2,
                                 output, sizeof(output), &decoded) == FRAME_BYTES / 2);
    CHECK(decoded.used_size == 0U);
    CHECK(g_decoder_opus.process(decoder, packets[1], FRAME_BYTES,
                                 output, sizeof(output), &decoded) == 0);
    CHECK(decoded.samples == FRAME_SAMPLES);

    uint8_t joined[FRAME_BYTES * 2];
    memcpy(joined, packets[2], FRAME_BYTES);
    memcpy(joined + FRAME_BYTES, packets[0], FRAME_BYTES);
    CHECK(g_decoder_opus.process(decoder, joined, sizeof(joined),
                                 output, sizeof(output), &decoded) == 0);
    CHECK(decoded.samples == FRAME_SAMPLES * 2U);
    CHECK(decoded.used_size == FRAME_SAMPLES * sizeof(int16_t) * 2U);

    CHECK(g_decoder_opus.stop(decoder) == OPRT_OK);
    opus_encoder_destroy(encoder);
    return 0;
}

int main(void)
{
    CHECK(test_registration_and_validation() == 0);
    CHECK(test_decode_frames() == 0);
    puts("PASS: raw Opus decoder host tests");
    return 0;
}
