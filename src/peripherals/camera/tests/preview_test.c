/**
 * @file preview_test.c
 * @brief ARM preview-only integration checks with restricted PSRAM.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#include "tdl_camera_frame_internal.h"
#include "ai_ui_camera.h"
#include "ai_video_input.h"
#include "tal_api.h"
#include <stdint.h>
#include <string.h>

#if defined(ENABLE_DMA2D) && ENABLE_DMA2D
#include "tal_dma2d.h"

/* Unicorn has no DMA2D peripheral. Exercise the software fallback on rejection. */
OPERATE_RET tal_dma2d_init(TAL_DMA2D_HANDLE_T *handle)
{
    *handle = (TAL_DMA2D_HANDLE_T)(uintptr_t)1;
    return OPRT_OK;
}
#if defined(TKL_DMA2D_HAS_CONVERT_YUV422)
OPERATE_RET tal_dma2d_convert_yuv422(TAL_DMA2D_HANDLE_T handle, TKL_DMA2D_FRAME_INFO_T *src,
                                    TKL_DMA2D_FRAME_INFO_T *dst, TUYA_YUV422_ORDER_E order)
#else
OPERATE_RET tal_dma2d_convert(TAL_DMA2D_HANDLE_T handle, TKL_DMA2D_FRAME_INFO_T *src, TKL_DMA2D_FRAME_INFO_T *dst)
#endif
{
    return OPRT_NOT_SUPPORTED;
}
OPERATE_RET tal_dma2d_wait_finish(TAL_DMA2D_HANDLE_T handle, uint32_t timeout_ms)
{
    return OPRT_COM_ERROR;
}
#endif

#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x))                                                                                                      \
            return __LINE__;                                                                                           \
    } while (0)
static uint8_t                   heap[128 * 1024] __attribute__((aligned(32)));
static uint32_t                  heap_used, psram_used;
static int                       live, fail_alloc, fail_read, fail_find, fail_open, opens, closes, starts, stops,
    flushes;
static bool                      test_streaming, fail_write;
static TDL_CAMERA_CFG_T          opened_cfg;
static TDL_CAMERA_FRAME_HANDLE_T flushed_frame;
static char                      selected_name[32];
void                             _fini(void) {}
uint32_t                         tal_system_enter_critical(void)
{
    return 0;
}
void tal_system_exit_critical(uint32_t mask)
{
    (void)mask;
}
OPERATE_RET tal_log_print_secure(BOOL_T constant, TAL_LOG_LEVEL_E level, const char *file, int line, const char *fmt,
                                 ...)
{
    (void)constant;
    (void)level;
    (void)file;
    (void)line;
    (void)fmt;
    return OPRT_OK;
}
void *tal_malloc(size_t size)
{
    if (fail_alloc)
        return NULL;
    size = (size + 31U) & ~31U;
    if (size > sizeof(heap) - heap_used)
        return NULL;
    void *p = heap + heap_used;
    heap_used += size;
    ++live;
    return p;
}
void tal_free(void *p)
{
    if (p != NULL)
        --live;
}
void *tkl_system_psram_malloc(size_t size)
{
    void *p = (void *)(uintptr_t)(0x90000000U + psram_used);
    psram_used += (size + 31U) & ~31U;
    ++live;
    return p;
}
void tkl_system_psram_free(void *p)
{
    if (p != NULL)
        --live;
}
void *tkl_system_memcpy(void *dst, const void *src, size_t len)
{
    if (fail_write && (uintptr_t)dst >= 0x90000000U)
        return NULL;
    if (fail_read && (uintptr_t)src >= 0x90000000U)
        return NULL;
    for (size_t i = 0; i < len; ++i) {
        uintptr_t in = (uintptr_t)src + i, out = (uintptr_t)dst + i;
        uint8_t   v;
        if (in >= 0x90000000U) {
            v = *(volatile uint32_t *)(in & ~3U) >> ((in & 3U) * 8U);
        } else {
            v = *(const uint8_t *)in;
        }
        if (out >= 0x90000000U) {
            volatile uint32_t *word  = (volatile uint32_t *)(out & ~3U);
            uint32_t           shift = (out & 3U) * 8U;
            *word                    = (*word & ~(255U << shift)) | ((uint32_t)v << shift);
        } else {
            *(uint8_t *)out = v;
        }
    }
    return dst;
}
TDL_CAMERA_HANDLE_T tdl_camera_find_dev(char *name)
{
    strcpy(selected_name, name);
    return fail_find ? NULL : (TDL_CAMERA_HANDLE_T)(uintptr_t)0x12340000U;
}
OPERATE_RET tdl_camera_dev_open(TDL_CAMERA_HANDLE_T camera, TDL_CAMERA_CFG_T *cfg)
{
    (void)camera;
    ++opens;
    opened_cfg = *cfg;
    test_streaming = !cfg->defer_start;
    return fail_open ? OPRT_COM_ERROR : OPRT_OK;
}
OPERATE_RET tdl_camera_dev_close(TDL_CAMERA_HANDLE_T camera)
{
    (void)camera;
    ++closes;
    return OPRT_OK;
}
OPERATE_RET tdl_camera_dev_start(TDL_CAMERA_HANDLE_T camera)
{
    (void)camera;
    ++starts;
    test_streaming = true;
    return OPRT_OK;
}
OPERATE_RET tdl_camera_dev_stop(TDL_CAMERA_HANDLE_T camera)
{
    (void)camera;
    if (test_streaming) {
        ++stops;
        test_streaming = false;
    }
    return OPRT_OK;
}
OPERATE_RET tdl_camera_take_photo(TDL_CAMERA_HANDLE_T camera, const TDL_CAMERA_PHOTO_CFG_T *cfg,
                                  TDL_CAMERA_FRAME_HANDLE_T *out_photo)
{
    (void)camera;
    (void)cfg;
    if (out_photo != NULL) {
        *out_photo = NULL;
    }
    return OPRT_NOT_SUPPORTED;
}
static void flush(TDL_CAMERA_FRAME_HANDLE_T frame)
{
    ++flushes;
    flushed_frame = frame;
}
int test_main(void)
{
    TDL_CAMERA_FRAME_HANDLE_T frame = NULL;
    uint8_t                   packed[44 * 9];
    uint16_t                  output[9 * 5];
    AI_UI_VIDEO_T             video = {.width = 18, .height = 9};
    CHECK(ai_video_start() == OPRT_RESOURCE_NOT_READY);
    fail_find = 1;
    CHECK(ai_video_init() == OPRT_NOT_FOUND);
    fail_find = 0;
    fail_open = 1;
    CHECK(ai_video_init() == OPRT_COM_ERROR);
    CHECK(ai_video_deinit() == OPRT_OK && closes == 0);
    fail_open = 0;
    CHECK(ai_video_init() == OPRT_OK && opens == 2);
    CHECK(strcmp(selected_name, COMP_AI_VIDEO_DEVICE_NAME) == 0);
    CHECK(ai_video_init() == OPRT_OK && opens == 2);
    CHECK(opened_cfg.out_fmt == TDL_CAMERA_FMT_YUV422 && opened_cfg.get_frame_cb == NULL &&
          opened_cfg.defer_start);
    CHECK(opened_cfg.get_frame_handle_cb != NULL && opened_cfg.width == 320 && opened_cfg.height == 240);
    CHECK(ai_video_take_photo(&frame) == OPRT_NOT_SUPPORTED && frame == NULL);
    CHECK(ai_video_take_photo(NULL) == OPRT_INVALID_PARM);
    CHECK(tdl_camera_frame_create(sizeof(packed), &frame) == OPRT_OK);
    video.frame = frame;
    CHECK(ai_video_set_yuv_frame_flush_cb(flush) == OPRT_OK);
    opened_cfg.get_frame_handle_cb(NULL, frame);
    CHECK(flushes == 0);
    CHECK(ai_video_start() == OPRT_OK);
    CHECK(starts == 1 && test_streaming);
    opened_cfg.get_frame_handle_cb(NULL, frame);
    CHECK(flushes == 1 && flushed_frame == frame);
    CHECK(ai_video_stop() == OPRT_OK);
    CHECK(stops == 1 && !test_streaming);
    opened_cfg.get_frame_handle_cb(NULL, frame);
    CHECK(flushes == 1);
    for (unsigned order = 0; order < 2; ++order) {
        memset(packed, 0x5A, sizeof(packed));
        for (unsigned y = 0; y < 9; ++y) {
            for (unsigned x = 0; x < 18; x += 2) {
                uint8_t  luma    = ((x / 2U + y) & 1U) ? 255 : 0;
                uint8_t *p       = packed + y * 44U + x * 2U;
                p[order ? 0 : 1] = p[order ? 2 : 3] = luma;
                p[order ? 1 : 0] = p[order ? 3 : 2] = 128;
            }
        }
        frame->info.data_len = 0;
        CHECK(tdl_camera_frame_append(frame, packed, sizeof(packed)) == OPRT_OK);
        frame->info.fmt       = TUYA_FRAME_FMT_YUV422;
        frame->info.width     = 18;
        frame->info.height    = 9;
        frame->info.stride    = 44;
        frame->info.yuv_order = order ? TUYA_YUV422_YUYV : TUYA_YUV422_UYVY;
        int before            = live;
        CHECK(ai_ui_camera_render_rgb565(&video, output, 9, 5) == OPRT_OK && live == before);
        for (unsigned y = 0; y < 5; ++y) {
            for (unsigned x = 0; x < 9; ++x) {
                CHECK(output[y * 9U + x] == (((x + y * 9U / 5U) & 1U) ? 0xFFFF : 0));
            }
        }
        /* Odd row widths force alternating two-byte offsets in restricted PSRAM. */
        uint16_t *external = tkl_system_psram_malloc(sizeof(output));
        uint16_t copy[9 * 5];
        CHECK(ai_ui_camera_render_rgb565(&video, external, 9, 5) == OPRT_OK);
        CHECK(tkl_system_memcpy(copy, external, sizeof(copy)) == copy);
        CHECK(memcmp(copy, output, sizeof(copy)) == 0);
        /* Compare against a full native conversion with a padded input stride. */
        uint16_t native[18 * 9], center[10 * 5];
        uint16_t *cropped = tkl_system_psram_malloc(sizeof(center));
        for (unsigned y = 0; y < 9; ++y) {
            for (unsigned x = 0; x < 18; ++x) {
                packed[y * 44U + x * 2U + (order ? 0 : 1)] = (uint8_t)(20U + x * 6U + y * 12U);
            }
        }
        frame->info.data_len = 0;
        CHECK(tdl_camera_frame_append(frame, packed, sizeof(packed)) == OPRT_OK);
        CHECK(ai_ui_camera_render_rgb565(&video, native, 18, 9) == OPRT_OK);
        CHECK(ai_ui_camera_crop_rgb565(&video, cropped, 10, 5) == OPRT_OK);
        CHECK(tkl_system_memcpy(center, cropped, sizeof(center)) == center);
        for (unsigned y = 0; y < 5; ++y) {
            CHECK(memcmp(center + y * 10, native + (y + 2) * 18 + 4, 10 * sizeof(uint16_t)) == 0);
        }
        uint16_t padded[16 * 5];
        uint16_t *slot = tkl_system_psram_malloc(sizeof(padded));
        memset(padded, 0xA5, sizeof(padded));
        CHECK(tkl_system_memcpy(slot, padded, sizeof(padded)) == slot);
        CHECK(tdl_camera_frame_crop_rgb565(frame, slot, 10, 5, 32) == OPRT_OK);
        CHECK(tkl_system_memcpy(padded, slot, sizeof(padded)) == padded);
        for (unsigned y = 0; y < 5; ++y) {
            CHECK(memcmp(padded + y * 16, center + y * 10, 20) == 0);
            for (unsigned x = 10; x < 16; ++x) CHECK(padded[y * 16 + x] == 0xA5A5);
        }
        CHECK(tdl_camera_frame_crop_rgb565(frame, slot, 10, 5, 18) == OPRT_INVALID_PARM);
        CHECK(tdl_camera_frame_crop_rgb565(frame, slot, 10, 5, 21) == OPRT_INVALID_PARM);
        tkl_system_psram_free(slot);
        CHECK(ai_ui_camera_crop_rgb565(&video, cropped, 20, 5) == OPRT_INVALID_PARM);
        CHECK(ai_ui_camera_crop_rgb565(&video, cropped, 10, 10) == OPRT_INVALID_PARM);
        CHECK(ai_ui_camera_crop_rgb565(&video, cropped, 8, 5) == OPRT_INVALID_PARM);
        fail_write = true;
        CHECK(ai_ui_camera_crop_rgb565(&video, cropped, 10, 5) == OPRT_COM_ERROR);
        tkl_system_psram_free(cropped);
        CHECK(ai_ui_camera_render_rgb565(&video, external, 9, 5) == OPRT_COM_ERROR);
        fail_write = false;
        tkl_system_psram_free(external);
        CHECK(live == before);
        fail_read = 1;
        CHECK(ai_ui_camera_render_rgb565(&video, output, 9, 5) == OPRT_COM_ERROR && live == before);
        fail_read  = 0;
        fail_alloc = 1;
        CHECK(ai_ui_camera_render_rgb565(&video, output, 9, 5) == OPRT_MALLOC_FAILED && live == before);
        fail_alloc = 0;
    }
    CHECK(ai_ui_camera_render_rgb565(&video, output, 0, 5) == OPRT_INVALID_PARM);
    CHECK(tdl_camera_frame_release(frame) == OPRT_OK && live == 0);
    CHECK(ai_video_deinit() == OPRT_OK && closes == 1);
    CHECK(ai_video_start() == OPRT_RESOURCE_NOT_READY);
    return 0;
}
