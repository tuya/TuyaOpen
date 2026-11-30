/**
 * @file tal_image_jpeg_encode.c
 * @brief Bounded strip JPEG encoding with SRAM working memory.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */
#include "tal_image_jpeg_encode.h"
#include "tal_memory.h"
#include <stdint.h>
#include <string.h>

#if defined(ENABLE_JPEG_ENCODER) && ENABLE_JPEG_ENCODER == 1
#include <stdio.h>
#include <setjmp.h>
#include "jpeglib.h"

typedef struct {
    struct jpeg_compress_struct    jpeg;
    struct jpeg_error_mgr          error;
    struct jpeg_destination_mgr    dest;
    jmp_buf                        jump;
    const TAL_IMAGE_JPEG_ENCODE_T *cfg;
    OPERATE_RET                    status;
    uint8_t                       *scratch;
    uint8_t                        output[1024];
} JPEG_ENCODE_STATE;

static void __encode_error(j_common_ptr common)
{
    JPEG_ENCODE_STATE *state = common->client_data;
    if (state->status == OPRT_OK) {
        state->status = OPRT_COM_ERROR;
    }
    longjmp(state->jump, 1);
}

static void __destination_init(j_compress_ptr jpeg)
{
    JPEG_ENCODE_STATE *state     = jpeg->client_data;
    state->dest.next_output_byte = state->output;
    state->dest.free_in_buffer   = sizeof(state->output);
}

static boolean __destination_full(j_compress_ptr jpeg)
{
    JPEG_ENCODE_STATE *state = jpeg->client_data;
    state->status            = state->cfg->write(state->cfg->context, state->output, sizeof(state->output));
    if (state->status != OPRT_OK) {
        longjmp(state->jump, 1);
    }
    __destination_init(jpeg);
    return TRUE;
}

static void __destination_end(j_compress_ptr jpeg)
{
    JPEG_ENCODE_STATE *state = jpeg->client_data;
    uint32_t           len   = sizeof(state->output) - state->dest.free_in_buffer;
    if (len != 0U) {
        state->status = state->cfg->write(state->cfg->context, state->output, len);
        if (state->status != OPRT_OK) {
            longjmp(state->jump, 1);
        }
    }
}
#endif

OPERATE_RET tal_image_jpeg_encode_yuv422(const TAL_IMAGE_JPEG_ENCODE_T *cfg)
{
    if (cfg == NULL || cfg->read == NULL || cfg->write == NULL || cfg->width == 0U || cfg->height == 0U ||
        (cfg->width & 1U) != 0U || cfg->stride < (uint32_t)cfg->width * 2U || cfg->quality == 0U ||
        cfg->quality > 100U || (cfg->order != TUYA_YUV422_UYVY && cfg->order != TUYA_YUV422_YUYV) ||
        (uint64_t)(cfg->height - 1U) * cfg->stride + (uint32_t)cfg->width * 2U > UINT32_MAX) {
        return OPRT_INVALID_PARM;
    }
#if defined(ENABLE_JPEG_ENCODER) && ENABLE_JPEG_ENCODER == 1
    JPEG_ENCODE_STATE *state  = tal_malloc(sizeof(*state));
    uint32_t           padded = ((uint32_t)cfg->width + 15U) & ~15U;
    OPERATE_RET        result;
    if (state == NULL) {
        return OPRT_MALLOC_FAILED;
    }
    memset(state, 0, sizeof(*state));
    state->cfg = cfg;
    /* Eight rows of Y, Cb and Cr, plus one packed source row. */
    state->scratch = tal_malloc(padded * 16U + (uint32_t)cfg->width * 2U);
    if (state->scratch == NULL) {
        tal_free(state);
        return OPRT_MALLOC_FAILED;
    }
    state->jpeg.err         = jpeg_std_error(&state->error);
    state->error.error_exit = __encode_error;
    state->jpeg.client_data = state;
    if (setjmp(state->jump) == 0) {
        jpeg_create_compress(&state->jpeg);
        state->jpeg.client_data         = state;
        state->dest.init_destination    = __destination_init;
        state->dest.empty_output_buffer = __destination_full;
        state->dest.term_destination    = __destination_end;
        state->jpeg.dest                = &state->dest;
        state->jpeg.image_width         = cfg->width;
        state->jpeg.image_height        = cfg->height;
        state->jpeg.input_components    = 3;
        state->jpeg.in_color_space      = JCS_YCbCr;
        jpeg_set_defaults(&state->jpeg);
        state->jpeg.raw_data_in                = TRUE;
        state->jpeg.optimize_coding            = FALSE;
        state->jpeg.comp_info[0].h_samp_factor = 2;
        state->jpeg.comp_info[0].v_samp_factor = 1;
        state->jpeg.comp_info[1].h_samp_factor = 1;
        state->jpeg.comp_info[1].v_samp_factor = 1;
        state->jpeg.comp_info[2].h_samp_factor = 1;
        state->jpeg.comp_info[2].v_samp_factor = 1;
        jpeg_set_quality(&state->jpeg, cfg->quality, TRUE);
        jpeg_start_compress(&state->jpeg, TRUE);
        while (state->jpeg.next_scanline < cfg->height) {
            JSAMPROW   y[8], cb[8], cr[8];
            JSAMPARRAY planes[3] = {y, cb, cr};
            uint8_t   *packed    = state->scratch + padded * 16U;
            for (uint32_t row = 0U; row < 8U; ++row) {
                uint32_t source_row = state->jpeg.next_scanline + row;
                if (source_row >= cfg->height) {
                    source_row = cfg->height - 1U;
                }
                state->status = cfg->read(cfg->context, source_row * cfg->stride, packed, cfg->width * 2U);
                if (state->status != OPRT_OK) {
                    longjmp(state->jump, 1);
                }
                y[row]  = state->scratch + row * padded;
                cb[row] = state->scratch + padded * 8U + row * (padded / 2U);
                cr[row] = state->scratch + padded * 12U + row * (padded / 2U);
                for (uint32_t x = 0U; x < padded; x += 2U) {
                    uint32_t       sx   = x < cfg->width ? x : cfg->width - 2U;
                    const uint8_t *pair = packed + sx * 2U;
                    bool           yuyv = cfg->order == TUYA_YUV422_YUYV;
                    y[row][x]           = pair[yuyv ? 0 : 1];
                    y[row][x + 1U]      = pair[yuyv ? 2 : 3];
                    cb[row][x / 2U]     = pair[yuyv ? 1 : 0];
                    cr[row][x / 2U]     = pair[yuyv ? 3 : 2];
                }
            }
            jpeg_write_raw_data(&state->jpeg, planes, 8);
        }
        jpeg_finish_compress(&state->jpeg);
    }
    result = state->status;
    jpeg_destroy_compress(&state->jpeg);
    tal_free(state->scratch);
    tal_free(state);
    return result;
#else
    return OPRT_NOT_SUPPORTED;
#endif
}
