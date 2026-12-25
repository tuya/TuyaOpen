/* Host shim for the JPEG row scaling regression test. */
#include "tal_image_jpeg_codec.h"
#include "tal_image_scale.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t peak, used, live;
static int reference, fail_copy, fail_alloc = -1;

void *Malloc(size_t size)
{
    if (reference) return malloc(size);
    if (fail_alloc == 0 || size > 12 * 1024) return NULL;
    if (fail_alloc > 0) --fail_alloc;
    size_t *p = malloc(sizeof(size_t) + size);
    assert(p);
    used += size;
    if (used > peak) peak = used;
    *p = size;
    return p + 1;
}

void Free(void *p)
{
    if (reference) {
        free(p);
        return;
    }
    if (!p) return;
    size_t *base = (size_t *)p - 1;
    used -= *base;
    free(base);
}

void *tkl_system_psram_malloc(size_t size)
{
    ++live;
    return malloc(size);
}

void tkl_system_psram_free(void *p)
{
    --live;
    free(p);
}

void *tkl_system_psram_memcpy(void *dst, const void *src, size_t size)
{
    return fail_copy ? NULL : memcpy(dst, src, size);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *file = fopen(argv[1], "rb");
    assert(file);
    uint8_t data[128 * 1024];
    size_t len = fread(data, 1, sizeof(data), file);
    fclose(file);

    TAL_IMAGE_JPEG_INFO_T info;
    assert(tal_image_jpeg_get_info(data, len, &info) == OPRT_OK);
    const uint16_t targets[][2] = {{248, 186}, {248, 331}, {128, 96}, {96, 128}, {13, 11}, {1, 1}};
    for (unsigned i = 0; i < sizeof(targets) / sizeof(targets[0]); ++i) {
        uint16_t w = info.width, h = info.height, dw = targets[i][0], dh = targets[i][1];
        for (int n = 0; n < 3 && w / 2 >= dw && h / 2 >= dh; ++n) {
            w /= 2;
            h /= 2;
        }
        uint8_t *pixels = malloc(w * h * 2U);
        TAL_IMAGE_JPEG_OUTPUT_T decoded = {pixels, w * h * 2U, w, h};
        assert(tal_image_jpeg_decode_rgb565(data, len, &decoded) == OPRT_OK);
        for (int method = 0; method < TAL_IMAGE_SCALE_MTH_COUNT; ++method) {
            TAL_IMAGE_SCALE_IN_T raw = {.buf = pixels, .width = w, .height = h, .method = method,
                                        .out_width = dw, .out_height = dh};
            TAL_IMAGE_JPEG_SCALE_IN_T jpg = {.data = data, .size = len, .method = method,
                                             .out_width = dw, .out_height = dh};
            TAL_IMAGE_SCALE_OUT_T full = {0}, streamed = {0};
            reference = 1;
            assert(tal_image_rgb565_scale(&raw, &full) == OPRT_OK);
            reference = 0;
            assert(tal_image_jpeg_scale_rgb565(&jpg, &streamed) == OPRT_OK);
            assert(streamed.width == dw && streamed.height == dh && streamed.size == full.size);
            assert(!memcmp(full.buf, streamed.buf, full.size));
            reference = 1;
            tal_image_scale_buf_free(&full);
            reference = 0;
            tal_image_scale_buf_free(&streamed);
            assert(!used && !live);
        }
        free(pixels);
    }
    assert(peak <= 10240U + 17U * info.width * 2U);
    TAL_IMAGE_JPEG_SCALE_IN_T jpg = {.data = data, .size = len, .out_width = 248, .out_height = 186};
    TAL_IMAGE_SCALE_OUT_T out = {0};
    for (int i = 0; i < 3; ++i) {
        fail_alloc = i;
        assert(tal_image_jpeg_scale_rgb565(&jpg, &out) != OPRT_OK && !used && !live);
    }
    fail_alloc = -1;
    fail_copy = 1;
    assert(tal_image_jpeg_scale_rgb565(&jpg, &out) != OPRT_OK && !used && !live);
    fail_copy = 0;
    jpg.size = 1;
    assert(tal_image_jpeg_scale_rgb565(&jpg, &out) == OPRT_INVALID_PARM && !used && !live);
    jpg.size = len / 2;
    assert(tal_image_jpeg_scale_rgb565(&jpg, &out) != OPRT_OK && !used && !live);
    printf("%ux%u peak decode workspace: %zu bytes\n", info.width, info.height, peak);
    return 0;
}
