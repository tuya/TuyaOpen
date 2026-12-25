/**
 * @file example_dma2d_selftest.c
 * @brief Self-test for the common tal_dma2d API on GD32H77X (IPA).
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "tal_api.h"
#include "tkl_output.h"

#include "tal_dma2d.h"
#include "tal_image_yuv422_to_rgb.h"

/* Round RGB565 rows to whole aligned pixels before sizing shared storage. */
#define ROUND_PITCH(n)    (((n) + DMA2D_DST_STRIDE_ALIGN - 1U) & ~(DMA2D_DST_STRIDE_ALIGN - 1U))
#define FRAME_WIDTH       (ROUND_PITCH(48U * 2U) / 2U)
#define FRAME_HEIGHT      32U
#define BLOCK_X           8U
#define BLOCK_Y           4U
#define BLOCK_WIDTH       24U
#define BLOCK_HEIGHT      8U
#define WAIT_TIMEOUT_MS   2000U

#define RGB565_BYTES      (FRAME_WIDTH * FRAME_HEIGHT * 2U)
#define RGB888_BYTES      (FRAME_WIDTH * FRAME_HEIGHT * 3U)

/* Keep the visible block width independent of the destination pitch.
 * The full-frame tests share the same storage and use 16-bit CPU accesses. */
#define DST_ALIGN       ((DMA2D_DST_ADDR_ALIGN < 2U) ? 2U : DMA2D_DST_ADDR_ALIGN)
#define BLOCK_ROW_BYTES (BLOCK_WIDTH * 2U)
#define BLOCK_STRIDE    ROUND_PITCH(BLOCK_ROW_BYTES)
/* For 3-byte pixels a power-of-two byte alignment also divides the pixel pitch. */
#define RGB888_PITCH    ROUND_PITCH(FRAME_WIDTH)
#define RGB888_STRIDE   (RGB888_PITCH * 3U)
#define BLOCK_PITCH     (BLOCK_STRIDE / 2U)
_Static_assert(BLOCK_STRIDE * BLOCK_HEIGHT <= RGB565_BYTES, "Block exceeds destination buffer");

/* Retain the result for targets without a serial console. */
static volatile uint32_t sg_selftest_passed;

static uint8_t sg_rgb565_src[RGB565_BYTES] __attribute__((aligned(32)));
static uint8_t sg_rgb565_dst[RGB565_BYTES] __attribute__((aligned(DST_ALIGN)));
static uint8_t sg_rgb888_src[RGB888_BYTES] __attribute__((aligned(32)));
static uint8_t sg_rgb888_dst[RGB888_STRIDE * FRAME_HEIGHT] __attribute__((aligned(DST_ALIGN)));
static uint8_t sg_yuv422_src[RGB565_BYTES] __attribute__((aligned(32)));
static uint8_t sg_rgb565_ref[RGB565_BYTES] __attribute__((aligned(32)));

static uint16_t __pack_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((uint16_t)(r >> 3) << 11) |
                      ((uint16_t)(g >> 2) << 5) |
                      (uint16_t)(b >> 3));
}

static void __fill_rgb565(uint8_t *buf)
{
    uint16_t *pixels = (uint16_t *)buf;

    for (uint32_t y = 0U; y < FRAME_HEIGHT; y++) {
        for (uint32_t x = 0U; x < FRAME_WIDTH; x++) {
            uint8_t r = (uint8_t)((x * 5U + y * 3U) & 0xFFU);
            uint8_t g = (uint8_t)((x * 7U + y * 11U) & 0xFFU);
            uint8_t b = (uint8_t)((x * 13U + y * 17U) & 0xFFU);

            pixels[y * FRAME_WIDTH + x] = __pack_rgb565(r, g, b);
        }
    }
}

static void __fill_rgb888(uint8_t *buf)
{
    for (uint32_t y = 0U; y < FRAME_HEIGHT; y++) {
        for (uint32_t x = 0U; x < FRAME_WIDTH; x++) {
            uint8_t *pixel = &buf[(y * FRAME_WIDTH + x) * 3U];

            pixel[0] = (uint8_t)((x * 5U + y * 3U) & 0xFFU);
            pixel[1] = (uint8_t)((x * 7U + y * 11U) & 0xFFU);
            pixel[2] = (uint8_t)((x * 13U + y * 17U) & 0xFFU);
        }
    }
}

static void __fill_uyvy(uint8_t *buf)
{
    for (uint32_t y = 0U; y < FRAME_HEIGHT; y++) {
        for (uint32_t x = 0U; x < FRAME_WIDTH; x += 2U) {
            uint8_t *pixel = &buf[(y * FRAME_WIDTH + x) * 2U];

            pixel[0] = (uint8_t)(16U + ((x * 3U + y * 5U) % 220U));  /* U0 */
            pixel[1] = (uint8_t)(16U + ((x * 7U + y * 11U) % 220U)); /* Y0 */
            pixel[2] = (uint8_t)(16U + ((x * 13U + y * 17U) % 220U)); /* V0 */
            pixel[3] = (uint8_t)(16U + ((x * 19U + y * 23U) % 220U)); /* Y1 */
        }
    }
}

static bool __wait_finish(TAL_DMA2D_HANDLE_T handle, const char *name)
{
    OPERATE_RET rt = tal_dma2d_wait_finish(handle, WAIT_TIMEOUT_MS);

    if (rt != OPRT_OK) {
        PR_ERR("%s: wait failed, rt=%d", name, rt);
        return false;
    }

    return true;
}

static bool __test_memcpy_full(TAL_DMA2D_HANDLE_T handle)
{
    TKL_DMA2D_FRAME_INFO_T src = {0};
    TKL_DMA2D_FRAME_INFO_T dst = {0};
    OPERATE_RET rt;

    __fill_rgb565(sg_rgb565_src);
    memset(sg_rgb565_dst, 0x5A, sizeof(sg_rgb565_dst));

    src.type = TUYA_FRAME_FMT_RGB565;
    src.pbuf = sg_rgb565_src;
    src.width = FRAME_WIDTH;
    src.height = FRAME_HEIGHT;

    dst.type = TUYA_FRAME_FMT_RGB565;
    dst.pbuf = sg_rgb565_dst;
    dst.width = FRAME_WIDTH;
    dst.height = FRAME_HEIGHT;

    rt = tal_dma2d_memcpy(handle, &src, &dst);
    if (rt != OPRT_OK) {
        PR_ERR("rgb565 full copy: start failed, rt=%d", rt);
        return false;
    }
    if (!__wait_finish(handle, "rgb565 full copy")) {
        return false;
    }

    if (memcmp(sg_rgb565_src, sg_rgb565_dst, sizeof(sg_rgb565_src)) != 0) {
        PR_ERR("rgb565 full copy: data mismatch");
        return false;
    }

    return true;
}

static bool __test_memcpy_block(TAL_DMA2D_HANDLE_T handle)
{
    TKL_DMA2D_FRAME_INFO_T src = {0};
    TKL_DMA2D_FRAME_INFO_T dst = {0};
    const uint16_t *src_pixels = (const uint16_t *)sg_rgb565_src;
    const uint16_t *dst_pixels = (const uint16_t *)sg_rgb565_dst;
    OPERATE_RET rt;

    __fill_rgb565(sg_rgb565_src);
    memset(sg_rgb565_dst, 0xA5, sizeof(sg_rgb565_dst));

    src.type = TUYA_FRAME_FMT_RGB565;
    src.pbuf = sg_rgb565_src;
    src.width = FRAME_WIDTH;
    src.height = FRAME_HEIGHT;
    src.axis.x_axis = BLOCK_X;
    src.axis.y_axis = BLOCK_Y;
    src.width_cp = BLOCK_WIDTH;
    src.height_cp = BLOCK_HEIGHT;

    dst.type = TUYA_FRAME_FMT_RGB565;
    dst.pbuf = sg_rgb565_dst;
    dst.width = BLOCK_PITCH;
    dst.height = BLOCK_HEIGHT;
    dst.width_cp = BLOCK_WIDTH;
    dst.height_cp = BLOCK_HEIGHT;

    rt = tal_dma2d_memcpy(handle, &src, &dst);
    if (rt != OPRT_OK) {
        PR_ERR("rgb565 block copy: start failed, rt=%d", rt);
        return false;
    }
    if (!__wait_finish(handle, "rgb565 block copy")) {
        return false;
    }

    for (uint32_t y = 0U; y < BLOCK_HEIGHT; y++) {
        for (uint32_t x = 0U; x < BLOCK_WIDTH; x++) {
            uint16_t expected = src_pixels[(BLOCK_Y + y) * FRAME_WIDTH + BLOCK_X + x];
            uint16_t actual = dst_pixels[y * BLOCK_PITCH + x];

            if (actual != expected) {
                PR_ERR("rgb565 block copy: mismatch at (%u,%u), 0x%04X != 0x%04X",
                       x, y, actual, expected);
                return false;
            }
        }
    }

    /* Check the padding of every row and all bytes beyond the final row. */
    for (uint32_t i = 0U; i < RGB565_BYTES; i++) {
        if (i < BLOCK_STRIDE * BLOCK_HEIGHT && i % BLOCK_STRIDE < BLOCK_ROW_BYTES) {
            continue;
        }
        if (sg_rgb565_dst[i] != 0xA5U) {
            PR_ERR("rgb565 block copy: wrote outside block at byte %u", (unsigned)i);
            return false;
        }
    }

    return true;
}

static bool __rgb888_padding_ok(void)
{
    for (uint32_t y = 0; y < FRAME_HEIGHT; ++y) {
        for (uint32_t x = FRAME_WIDTH * 3U; x < RGB888_STRIDE; ++x) {
            if (sg_rgb888_dst[y * RGB888_STRIDE + x] != 0xA5U) {
                PR_ERR("RGB888 row %u padding overwritten", (unsigned)y);
                return false;
            }
        }
    }
    return true;
}

static bool __test_rgb565_to_rgb888(TAL_DMA2D_HANDLE_T handle)
{
    TKL_DMA2D_FRAME_INFO_T src = {0};
    TKL_DMA2D_FRAME_INFO_T dst = {0};
    const uint16_t *src_pixels = (const uint16_t *)sg_rgb565_src;
    OPERATE_RET rt;

    __fill_rgb565(sg_rgb565_src);
    memset(sg_rgb888_dst, 0xA5, sizeof(sg_rgb888_dst));

    src.type = TUYA_FRAME_FMT_RGB565;
    src.pbuf = sg_rgb565_src;
    src.width = FRAME_WIDTH;
    src.height = FRAME_HEIGHT;

    dst.type = TUYA_FRAME_FMT_RGB888;
    dst.pbuf = sg_rgb888_dst;
    dst.width = RGB888_PITCH;
    dst.height = FRAME_HEIGHT;

    rt = tal_dma2d_convert(handle, &src, &dst);
    if (rt != OPRT_OK) {
        PR_ERR("rgb565->rgb888: start failed, rt=%d", rt);
        return false;
    }
    if (!__wait_finish(handle, "rgb565->rgb888")) {
        return false;
    }

    for (uint32_t i = 0U; i < FRAME_WIDTH * FRAME_HEIGHT; i++) {
        uint16_t value = src_pixels[i];
        uint8_t r5 = (uint8_t)((value >> 11) & 0x1FU);
        uint8_t g6 = (uint8_t)((value >> 5) & 0x3FU);
        uint8_t b5 = (uint8_t)(value & 0x1FU);
        uint8_t expected[3] = {
            (uint8_t)((r5 << 3) | (r5 >> 2)),
            (uint8_t)((g6 << 2) | (g6 >> 4)),
            (uint8_t)((b5 << 3) | (b5 >> 2)),
        };
        const uint8_t *actual = &sg_rgb888_dst[(i / FRAME_WIDTH) * RGB888_STRIDE + (i % FRAME_WIDTH) * 3U];

        for (uint32_t c = 0U; c < 3U; c++) {
            int diff = (int)actual[c] - (int)expected[c];

            if (diff < 0) {
                diff = -diff;
            }
            if (diff > 7) {
                PR_ERR("rgb565->rgb888: pixel %u channel %u is %u, expected %u",
                       i, c, actual[c], expected[c]);
                return false;
            }
        }
    }

    return __rgb888_padding_ok();
}

static bool __test_rgb888_to_rgb565(TAL_DMA2D_HANDLE_T handle)
{
    TKL_DMA2D_FRAME_INFO_T src = {
        .type = TUYA_FRAME_FMT_RGB888, .pbuf = sg_rgb888_src, .width = FRAME_WIDTH, .height = FRAME_HEIGHT,
    };
    TKL_DMA2D_FRAME_INFO_T dst = {
        .type = TUYA_FRAME_FMT_RGB565, .pbuf = sg_rgb565_dst, .width = FRAME_WIDTH, .height = FRAME_HEIGHT,
    };
    const uint16_t *pixels = (const uint16_t *)sg_rgb565_dst;

    /* Independent R,G,B input catches swapped channels even if both
     * directions of a round-trip were to make the same mistake. */
    __fill_rgb888(sg_rgb888_src);
    memset(sg_rgb565_dst, 0, sizeof(sg_rgb565_dst));
    OPERATE_RET rt = tal_dma2d_convert(handle, &src, &dst);
    if (rt != OPRT_OK) {
        PR_ERR("rgb888->rgb565: start failed, rt=%d", rt);
        return false;
    }
    if (!__wait_finish(handle, "rgb888->rgb565")) {
        return false;
    }

    for (uint32_t i = 0U; i < FRAME_WIDTH * FRAME_HEIGHT; i++) {
        const uint8_t *rgb = &sg_rgb888_src[i * 3U];
        uint16_t expected = __pack_rgb565(rgb[0], rgb[1], rgb[2]);
        if (pixels[i] != expected) {
            PR_ERR("rgb888->rgb565: pixel %u is %04x, expected %04x", i, pixels[i], expected);
            return false;
        }
    }
    return true;
}

static bool __test_rgb888_memcpy(TAL_DMA2D_HANDLE_T handle)
{
    TKL_DMA2D_FRAME_INFO_T src = {0};
    TKL_DMA2D_FRAME_INFO_T dst = {0};
    OPERATE_RET rt;

    __fill_rgb888(sg_rgb888_src);
    memset(sg_rgb888_dst, 0xA5, sizeof(sg_rgb888_dst));

    src.type = TUYA_FRAME_FMT_RGB888;
    src.pbuf = sg_rgb888_src;
    src.width = FRAME_WIDTH;
    src.height = FRAME_HEIGHT;

    dst.type = TUYA_FRAME_FMT_RGB888;
    dst.pbuf = sg_rgb888_dst;
    dst.width = RGB888_PITCH;
    dst.height = FRAME_HEIGHT;

    rt = tal_dma2d_convert(handle, &src, &dst);
    if (rt != OPRT_OK) {
        PR_ERR("rgb888 memcpy: start failed, rt=%d", rt);
        return false;
    }
    if (!__wait_finish(handle, "rgb888 memcpy")) {
        return false;
    }

    for (uint32_t y = 0; y < FRAME_HEIGHT; ++y) {
        if (memcmp(sg_rgb888_src + y * FRAME_WIDTH * 3U, sg_rgb888_dst + y * RGB888_STRIDE,
                   FRAME_WIDTH * 3U) != 0) {
            PR_ERR("rgb888 memcpy: row %u mismatch", (unsigned)y);
            return false;
        }
    }

    return __rgb888_padding_ok();
}
static bool __test_uyvy_to_rgb565(TAL_DMA2D_HANDLE_T handle)
{
    TKL_DMA2D_FRAME_INFO_T src = {0};
    TKL_DMA2D_FRAME_INFO_T dst = {0};
    TAL_IMAGE_YUV422_TO_RGB_T conv = {0};
    const uint16_t *actual_pixels = (const uint16_t *)sg_rgb565_dst;
    const uint16_t *ref_pixels = (const uint16_t *)sg_rgb565_ref;
    uint32_t max_diff = 0U;
    OPERATE_RET rt;

    __fill_uyvy(sg_yuv422_src);
    memset(sg_rgb565_dst, 0, sizeof(sg_rgb565_dst));
    memset(sg_rgb565_ref, 0, sizeof(sg_rgb565_ref));

    src.type = TUYA_FRAME_FMT_YUV422;
    src.pbuf = sg_yuv422_src;
    src.width = FRAME_WIDTH;
    src.height = FRAME_HEIGHT;

    dst.type = TUYA_FRAME_FMT_RGB565;
    dst.pbuf = sg_rgb565_dst;
    dst.width = FRAME_WIDTH;
    dst.height = FRAME_HEIGHT;

    rt = tal_dma2d_convert(handle, &src, &dst);
    if (rt != OPRT_OK) {
        PR_ERR("uyvy->rgb565: start failed, rt=%d", rt);
        return false;
    }
    if (!__wait_finish(handle, "uyvy->rgb565")) {
        return false;
    }

    conv.in_buf = sg_yuv422_src;
    conv.in_width = FRAME_WIDTH;
    conv.in_height = FRAME_HEIGHT;
    conv.out_buf = sg_rgb565_ref;
    conv.out_width = FRAME_WIDTH;
    conv.out_height = FRAME_HEIGHT;
    conv.in_order = TUYA_YUV422_UYVY;

    rt = tal_image_sw_convert_yuv422_to_rgb565(&conv);
    if (rt != OPRT_OK) {
        PR_ERR("uyvy->rgb565: software reference failed, rt=%d", rt);
        return false;
    }

    for (uint32_t i = 0U; i < FRAME_WIDTH * FRAME_HEIGHT; i++) {
        uint16_t actual = actual_pixels[i];
        uint16_t expected = ref_pixels[i];
        uint8_t actual_ch[3] = {
            (uint8_t)((actual >> 11) & 0x1FU),
            (uint8_t)((actual >> 5) & 0x3FU),
            (uint8_t)(actual & 0x1FU),
        };
        uint8_t expected_ch[3] = {
            (uint8_t)((expected >> 11) & 0x1FU),
            (uint8_t)((expected >> 5) & 0x3FU),
            (uint8_t)(expected & 0x1FU),
        };

        for (uint32_t c = 0U; c < 3U; c++) {
            uint32_t diff = actual_ch[c] > expected_ch[c] ?
                            (uint32_t)(actual_ch[c] - expected_ch[c]) :
                            (uint32_t)(expected_ch[c] - actual_ch[c]);

            if (diff > max_diff) {
                max_diff = diff;
            }
            if (diff > 8U) {
                PR_ERR("uyvy->rgb565: pixel %u channel %u is %u, expected %u",
                       i, c, actual_ch[c], expected_ch[c]);
                return false;
            }
        }
    }

    PR_NOTICE("uyvy->rgb565: max channel delta %u", max_diff);
    return true;
}

static bool __test_multi_handle(void)
{
    TAL_DMA2D_HANDLE_T first = NULL;
    TAL_DMA2D_HANDLE_T second = NULL;
    TKL_DMA2D_FRAME_INFO_T src = {0};
    TKL_DMA2D_FRAME_INFO_T dst = {0};
    OPERATE_RET rt;

    rt = tal_dma2d_init(&first);
    if (rt != OPRT_OK) {
        PR_ERR("multi-handle: first init failed, rt=%d", rt);
        return false;
    }
    rt = tal_dma2d_init(&second);
    if (rt != OPRT_OK) {
        PR_ERR("multi-handle: second init failed, rt=%d", rt);
        tal_dma2d_deinit(first);
        return false;
    }

    rt = tal_dma2d_deinit(first);
    if (rt != OPRT_OK) {
        PR_ERR("multi-handle: first deinit failed, rt=%d", rt);
        tal_dma2d_deinit(second);
        return false;
    }

    __fill_rgb565(sg_rgb565_src);
    memset(sg_rgb565_dst, 0x3C, sizeof(sg_rgb565_dst));

    src.type = TUYA_FRAME_FMT_RGB565;
    src.pbuf = sg_rgb565_src;
    src.width = FRAME_WIDTH;
    src.height = FRAME_HEIGHT;

    dst.type = TUYA_FRAME_FMT_RGB565;
    dst.pbuf = sg_rgb565_dst;
    dst.width = FRAME_WIDTH;
    dst.height = FRAME_HEIGHT;

    rt = tal_dma2d_memcpy(second, &src, &dst);
    if (rt != OPRT_OK) {
        PR_ERR("multi-handle: copy after first deinit failed, rt=%d", rt);
        tal_dma2d_deinit(second);
        return false;
    }
    if (!__wait_finish(second, "multi-handle copy")) {
        tal_dma2d_deinit(second);
        return false;
    }
    if (memcmp(sg_rgb565_src, sg_rgb565_dst, sizeof(sg_rgb565_src)) != 0) {
        PR_ERR("multi-handle: data mismatch");
        tal_dma2d_deinit(second);
        return false;
    }

    rt = tal_dma2d_deinit(second);
    if (rt != OPRT_OK) {
        PR_ERR("multi-handle: second deinit failed, rt=%d", rt);
        return false;
    }

    return true;
}
static void __run_selftest(void)
{
    TAL_DMA2D_HANDLE_T handle = NULL;
    const uint32_t total = 7U;
    uint32_t passed = 0U;
    OPERATE_RET rt;

    tal_log_init(TAL_LOG_LEVEL_DEBUG, 4096, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    PR_NOTICE("DMA2D selftest: frame %ux%u, block %ux%u at (%u,%u)",
              FRAME_WIDTH, FRAME_HEIGHT, BLOCK_WIDTH, BLOCK_HEIGHT, BLOCK_X, BLOCK_Y);

    rt = tal_dma2d_init(&handle);
    if (rt != OPRT_OK) {
        PR_ERR("tal_dma2d_init failed, rt=%d", rt);
        PR_NOTICE("DMA2D selftest: 0/%u passed", total);
        return;
    }

    if (__test_memcpy_full(handle)) {
        passed++;
        PR_NOTICE("PASS rgb565 full-frame copy");
    }
    if (__test_memcpy_block(handle)) {
        passed++;
        PR_NOTICE("PASS rgb565 block copy with stride");
    }
    if (__test_rgb565_to_rgb888(handle)) {
        passed++;
        PR_NOTICE("PASS rgb565 -> rgb888");
    }
    if (__test_rgb888_memcpy(handle)) {
        passed++;
        PR_NOTICE("PASS rgb888 full-frame copy");
    }
    if (__test_uyvy_to_rgb565(handle)) {
        passed++;
        PR_NOTICE("PASS uyvy422 -> rgb565");
    }
    if (__test_multi_handle()) {
        passed++;
        PR_NOTICE("PASS multiple handles share hardware");
    }

    if (__test_rgb888_to_rgb565(handle)) {
        passed++;
        PR_NOTICE("PASS rgb888 -> rgb565");
    }

    rt = tal_dma2d_deinit(handle);
    if (rt != OPRT_OK) {
        PR_ERR("tal_dma2d_deinit failed, rt=%d", rt);
    }

    sg_selftest_passed = passed;
    PR_NOTICE("DMA2D selftest: %u/%u passed", passed, total);
}

#if OPERATING_SYSTEM == SYSTEM_LINUX
void main(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    __run_selftest();
    while (1) {
        tal_system_sleep(500U);
    }
}
#else
static THREAD_HANDLE sg_app_thread;

static void __app_thread(void *arg)
{
    (void)arg;

    __run_selftest();

    tal_thread_delete(sg_app_thread);
    sg_app_thread = NULL;
}

void tuya_app_main(void)
{
    THREAD_CFG_T cfg = {
        .stackDepth = 4096,
        .priority = THREAD_PRIO_1,
        .thrdname = "dma2d_test",
    };

    tal_thread_create_and_start(&sg_app_thread, NULL, NULL, __app_thread, NULL, &cfg);
}
#endif