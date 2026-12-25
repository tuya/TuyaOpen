/**
 * @file tal_image_jpeg_codec.c
 * @brief JPEG decode implementation: libjpeg-turbo or tjpgd backend.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_image_jpeg_codec.h"
#include "tuya_error_code.h"
#include "tal_memory.h"
#include "tal_mutex.h"
#include <string.h>

#if defined(ENABLE_LIBJPEGTURBO)
#include "turbojpeg.h"
#else
#include "tjpgd/tjpgd.h"
#include "tal_image_jpeg_rows.h"
#endif

/***********************************************************
************************macro define************************
***********************************************************/
#if !defined(ENABLE_LIBJPEGTURBO)
#define TJPGD_WORKBUF_SIZE  (10*1024)
#endif

/***********************************************************
***********************typedef define***********************
***********************************************************/
#if !defined(ENABLE_LIBJPEGTURBO)
/** Memory stream for tjpgd input */
typedef struct {
    const uint8_t *data;
    uint32_t       size;
    uint32_t       pos;
} jpeg_mem_stream_t;
#endif

/***********************************************************
*********************static declarations*******************
***********************************************************/
#if !defined(ENABLE_LIBJPEGTURBO)
static size_t tjpgd_input_func(JDEC *jd, uint8_t *buf, size_t ndata);
static int    tjpgd_outfunc_rgb888(JDEC *jd, void *bitmap, JRECT *rect);
static int    tjpgd_outfunc_rgb565(JDEC *jd, void *bitmap, JRECT *rect);
static int    tjpgd_outfunc_gray(JDEC *jd, void *bitmap, JRECT *rect);
#endif

/** Output context for tjpgd outfunc */
typedef struct {
    uint8_t  *out_buf;
    uint16_t  out_width;
    uint16_t  out_height;
    uint8_t   format; /* 0: rgb888, 1: rgb565, 2: gray */
} tjpgd_out_ctx_t;

#if !defined(ENABLE_LIBJPEGTURBO)
static tjpgd_out_ctx_t s_out_ctx;
/* Mutex protecting s_out_ctx and jd_decomp. Required on SMP platforms (e.g.
 * T5AI dual-core) where concurrent callers (display decode vs. printer decode)
 * would otherwise race on the shared global output context. */
static MUTEX_HANDLE sg_jpeg_decode_mutex = NULL;

static void __jpeg_decode_mutex_ensure(void)
{
    if (sg_jpeg_decode_mutex == NULL) {
        tal_mutex_create_init(&sg_jpeg_decode_mutex);
    }
}
#endif

/* Pick the smallest power-of-two decode scale that still covers the target,
 * so callers never need a full-resolution intermediate buffer. */
static uint8_t __jpeg_pick_scale(uint16_t src_w, uint16_t src_h, uint16_t out_w, uint16_t out_h,
                                 uint16_t *dec_w, uint16_t *dec_h)
{
    uint8_t  scale = 0;
    uint16_t w     = src_w;
    uint16_t h     = src_h;

    while (scale < 3 && (w >> 1u) >= out_w && (h >> 1u) >= out_h) {
        scale++;
        w = (uint16_t)(w >> 1u);
        h = (uint16_t)(h >> 1u);
    }
    *dec_w = w;
    *dec_h = h;
    return scale;
}

/* Nearest-neighbor scale of RGB565 / RGB888 images */
static void __rgb565_scale_nn(const uint8_t *src, uint16_t sw, uint16_t sh,
                              uint8_t *dst, uint16_t dw, uint16_t dh)
{
    const uint16_t *s16 = (const uint16_t *)src;
    uint16_t       *d16 = (uint16_t *)dst;

    for (uint16_t dy = 0; dy < dh; dy++) {
        uint32_t sy = (uint32_t)dy * sh / dh;
        for (uint16_t dx = 0; dx < dw; dx++) {
            uint32_t sx = (uint32_t)dx * sw / dw;
            d16[(uint32_t)dy * dw + dx] = s16[sy * sw + sx];
        }
    }
}

static void __rgb888_scale_nn(const uint8_t *src, uint16_t sw, uint16_t sh,
                              uint8_t *dst, uint16_t dw, uint16_t dh)
{
    for (uint16_t dy = 0; dy < dh; dy++) {
        uint32_t sy = (uint32_t)dy * sh / dh;
        for (uint16_t dx = 0; dx < dw; dx++) {
            uint32_t sx = (uint32_t)dx * sw / dw;
            const uint8_t *s = src + ((uint32_t)sy * sw + sx) * 3u;
            uint8_t       *d = dst + ((uint32_t)dy * dw + dx) * 3u;
            d[0] = s[0];
            d[1] = s[1];
            d[2] = s[2];
        }
    }
}

/* Nearest-neighbor scale of an 8-bit grayscale image */
static void __gray_scale_nn(const uint8_t *src, uint16_t sw, uint16_t sh,
                             uint8_t *dst, uint16_t dw, uint16_t dh)
{
    uint16_t dy, dx;
    for (dy = 0; dy < dh; dy++) {
        uint16_t sy = (uint16_t)((uint32_t)dy * sh / dh);
        for (dx = 0; dx < dw; dx++) {
            uint16_t sx = (uint16_t)((uint32_t)dx * sw / dw);
            dst[(uint32_t)dy * dw + dx] = src[(uint32_t)sy * sw + sx];
        }
    }
}

/***********************************************************
*********************static functions***********************
***********************************************************/

#if !defined(ENABLE_LIBJPEGTURBO)
static size_t tjpgd_input_func(JDEC *jd, uint8_t *buf, size_t ndata)
{
    jpeg_mem_stream_t *stream;
    uint32_t left;
    size_t   n;

    if (jd == NULL || jd->device == NULL) {
        return 0;
    }
    stream = (jpeg_mem_stream_t *)jd->device;

    if (stream->pos >= stream->size) {
        return 0;
    }
    left = stream->size - stream->pos;
    n    = (ndata <= (size_t)left) ? ndata : (size_t)left;

    if (buf != NULL && n > 0) {
        memcpy(buf, stream->data + stream->pos, n);
    }
    stream->pos += (uint32_t)n;
    return n;
}

static int tjpgd_outfunc_rgb888(JDEC *jd, void *bitmap, JRECT *rect)
{
    const uint8_t *src;
    uint8_t       *dst;
    uint16_t       y, w, stride;

    (void)jd;
    if (bitmap == NULL || rect == NULL || s_out_ctx.out_buf == NULL) {
        return 0;
    }
    w      = (uint16_t)(rect->right - rect->left + 1);
    stride = s_out_ctx.out_width * 3u;
    src    = (const uint8_t *)bitmap;

    for (y = rect->top; y <= rect->bottom; y++) {
        dst = s_out_ctx.out_buf + (uint32_t)y * stride + (uint32_t)rect->left * 3u;
        memcpy(dst, src, (size_t)w * 3u);
        src += (size_t)w * 3u;
    }
    return 1;
}

/* TJpgDec supplies packed BGR blocks, including clipped edge blocks. */
static void __unpack_rgb565(uint16_t *dst, uint32_t stride, const uint8_t *src, const JRECT *rect)
{
    for (uint32_t y = rect->top; y <= rect->bottom; ++y) {
        for (uint32_t x = rect->left; x <= rect->right; ++x) {
            dst[x] = (uint16_t)(((src[2] & 0xf8U) << 8) | ((src[1] & 0xfcU) << 3) | (src[0] >> 3));
            src += 3;
        }
        dst += stride;
    }
}

static int tjpgd_outfunc_rgb565(JDEC *jd, void *bitmap, JRECT *rect)
{
    (void)jd;
    if (!bitmap || !rect || !s_out_ctx.out_buf) return 0;
    uint32_t width = s_out_ctx.out_width;
    __unpack_rgb565((uint16_t *)s_out_ctx.out_buf + rect->top * width, width, bitmap, rect);
    return 1;
}

typedef struct {
    jpeg_mem_stream_t input; /* First member for tjpgd_input_func. */
    uint16_t *rows;
    uint16_t width;
    JPEG_RGB565_ROW_CB emit;
    void *context;
    OPERATE_RET status;
} JPEG_STRIP_T;

static int __jpeg_strip_output(JDEC *jd, void *bitmap, JRECT *rect)
{
    JPEG_STRIP_T *strip = jd->device;
    uint32_t width = strip->width;
    /* Blocks arrive left to right. Row zero holds the preceding strip's last line. */
    __unpack_rgb565(strip->rows + width, width, bitmap, rect);
    if (rect->right + 1U != width) return 1;

    const uint16_t *row = strip->rows;
    for (uint32_t y = rect->top; y <= rect->bottom; ++y) {
        row += width;
        strip->status = strip->emit(strip->context, y, y ? row - width : row, row);
        if (strip->status != OPRT_OK) return 0;
    }
    memcpy(strip->rows, row, width * sizeof(*row));
    return 1;
}

OPERATE_RET tal_image_jpeg_rgb565_rows(const uint8_t *data, uint32_t size, uint8_t scale,
                                      uint16_t width, uint16_t height, JPEG_RGB565_ROW_CB emit, void *context)
{
    if (!data || !size || !width || !height || !emit || scale > 3U) return OPRT_INVALID_PARM;
    JPEG_STRIP_T strip = {.input = {data, size, 0}, .width = width, .emit = emit, .context = context};
    JDEC jd;
    void *pool = Malloc(TJPGD_WORKBUF_SIZE);
    if (!pool) return OPRT_MALLOC_FAILED;
    if (jd_prepare(&jd, tjpgd_input_func, pool, TJPGD_WORKBUF_SIZE, &strip) != JDR_OK ||
        (jd.width >> scale) != width || (jd.height >> scale) != height) {
        Free(pool);
        return OPRT_COM_ERROR;
    }
    uint32_t lines = (jd.msy * 8U) >> scale;
    strip.rows = Malloc((lines + 1U) * width * sizeof(uint16_t));
    if (!strip.rows) {
        Free(pool);
        return OPRT_MALLOC_FAILED;
    }
    /* This path has no shared output state. */
    JRESULT rc = jd_decomp(&jd, __jpeg_strip_output, scale);
    Free(strip.rows);
    Free(pool);
    if (strip.status != OPRT_OK) return strip.status;
    return rc == JDR_OK ? OPRT_OK : OPRT_COM_ERROR;
}

static int tjpgd_outfunc_gray(JDEC *jd, void *bitmap, JRECT *rect)
{
    const uint8_t *src;
    uint8_t       *dst;
    uint16_t       y, x, w, stride;
    uint16_t       gray;

    (void)jd;
    if (bitmap == NULL || rect == NULL || s_out_ctx.out_buf == NULL) {
        return 0;
    }
    w      = (uint16_t)(rect->right - rect->left + 1);
    stride = s_out_ctx.out_width;
    src    = (const uint8_t *)bitmap;

    /* tjpgd outputs pixels in B-G-R order */
    for (y = rect->top; y <= rect->bottom; y++) {
        dst = s_out_ctx.out_buf + (uint32_t)y * stride + rect->left;
        for (x = 0; x < w; x++) {
            /* Y = 0.299*R + 0.587*G + 0.114*B; src order is B, G, R */
            gray = (uint16_t)((117u * (uint16_t)src[0] + 601u * (uint16_t)src[1] + 306u * (uint16_t)src[2]) >> 10);
            if (gray > 255u) {
                gray = 255u;
            }
            *dst++ = (uint8_t)gray;
            src   += 3;
        }
    }
    return 1;
}
#endif

/***********************************************************
*********************public functions***********************
***********************************************************/

OPERATE_RET tal_image_jpeg_get_info(const uint8_t *jpeg_data,
                                    uint32_t       jpeg_size,
                                    TAL_IMAGE_JPEG_INFO_T *info)
{
    if (jpeg_data == NULL || jpeg_size < 2U || info == NULL) {
        return OPRT_INVALID_PARM;
    }

    if (jpeg_data[0] != 0xFFu || jpeg_data[1] != 0xD8u) {
        return OPRT_INVALID_PARM;
    }

#if defined(ENABLE_LIBJPEGTURBO)
    {
        tjhandle    handle;
        int         w, h, subsamp;
        int         ret;

        handle = tjInitDecompress();
        if (handle == NULL) {
            return OPRT_COM_ERROR;
        }
        ret = tjDecompressHeader2(handle, (unsigned char *)jpeg_data, (unsigned long)jpeg_size,
                                 &w, &h, &subsamp);
        tjDestroy(handle);
        if (ret != 0) {
            return OPRT_COM_ERROR;
        }
        if (w <= 0 || h <= 0 || w > 65535 || h > 65535) {
            return OPRT_INVALID_PARM;
        }
        info->width        = (uint16_t)w;
        info->height       = (uint16_t)h;
        info->n_components = (subsamp == TJSAMP_GRAY) ? (uint8_t)1 : (uint8_t)3;
    }
#else
    {
        JDEC            jd;
        uint8_t        *workbuf;
        jpeg_mem_stream_t stream;
        JRESULT         rc;

        workbuf = (uint8_t *)Malloc(TJPGD_WORKBUF_SIZE);
        if (workbuf == NULL) {
            return OPRT_MALLOC_FAILED;
        }

        memset(&stream, 0, sizeof(stream));
        stream.data = jpeg_data;
        stream.size = jpeg_size;
        stream.pos  = 0;

        rc = jd_prepare(&jd, tjpgd_input_func, workbuf, (size_t)TJPGD_WORKBUF_SIZE, &stream);
        if (rc != JDR_OK) {
            Free(workbuf);
            return OPRT_COM_ERROR;
        }
        info->width        = jd.width;
        info->height       = jd.height;
        info->n_components = jd.ncomp;
        Free(workbuf);
    }
#endif
    return OPRT_OK;
}

OPERATE_RET tal_image_jpeg_decode_rgb565(const uint8_t *jpeg_data,
                                         uint32_t       jpeg_size,
                                         TAL_IMAGE_JPEG_OUTPUT_T *out)
{
    if (jpeg_data == NULL || out == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (out->out_buf == NULL || out->out_buf_size == 0) {
        return OPRT_INVALID_PARM;
    }

#if defined(ENABLE_LIBJPEGTURBO)
    {
        tjhandle  handle;
        int       w, h, subsamp;
        int       ret;
        uint32_t  need_rgb;
        uint8_t  *rgb_buf = NULL;
        uint32_t  i, pixels;
        const uint8_t *s;
        uint16_t *d;

        handle = tjInitDecompress();
        if (handle == NULL) {
            return OPRT_COM_ERROR;
        }
        ret = tjDecompressHeader2(handle, (unsigned char *)jpeg_data, (unsigned long)jpeg_size,
                                 &w, &h, &subsamp);
        if (ret != 0) {
            tjDestroy(handle);
            return OPRT_COM_ERROR;
        }
        if (w <= 0 || h <= 0 || (unsigned int)w != out->out_width || (unsigned int)h != out->out_height) {
            tjDestroy(handle);
            return OPRT_INVALID_PARM;
        }
        need_rgb = (uint32_t)w * (uint32_t)h * 3u;
        if (subsamp == TJSAMP_GRAY) {
            ret = tjDecompress2(handle, jpeg_data, (unsigned long)jpeg_size,
                               out->out_buf, w, 0, h, TJPF_GRAY, 0);
            tjDestroy(handle);
            if (ret != 0) {
                return OPRT_COM_ERROR;
            }
            /* In-place convert gray (1 byte/pixel) to RGB565 (2 bytes/pixel) from end to avoid overwrite */
            pixels = (uint32_t)w * (uint32_t)h;
            s      = out->out_buf + pixels - 1;
            d      = (uint16_t *)out->out_buf + (pixels - 1);
            for (i = pixels; i > 0; i--) {
                uint16_t g = (uint16_t)*s--;
                *d-- = (uint16_t)((g & 0xF8u) << 8 | (g & 0xFCu) << 3 | (g >> 3));
            }
        } else {
            rgb_buf = (uint8_t *)Malloc(need_rgb);
            if (rgb_buf == NULL) {
                tjDestroy(handle);
                return OPRT_MALLOC_FAILED;
            }
            ret = tjDecompress2(handle, jpeg_data, (unsigned long)jpeg_size,
                               rgb_buf, w, 0, h, TJPF_RGB, 0);
            tjDestroy(handle);
            if (ret != 0) {
                Free(rgb_buf);
                return OPRT_COM_ERROR;
            }
            pixels = (uint32_t)w * (uint32_t)h;
            s      = rgb_buf + (pixels - 1) * 3u;
            d      = (uint16_t *)out->out_buf + (pixels - 1);
            for (i = pixels; i > 0; i--) {
                uint16_t r = (uint16_t)s[0], g = (uint16_t)s[1], b = (uint16_t)s[2];
                *d-- = (uint16_t)((r & 0xF8u) << 8 | (g & 0xFCu) << 3 | (b >> 3));
                s -= 3;
            }
            Free(rgb_buf);
        }
    }
#else
    {
        JDEC              jd;
        uint8_t          *workbuf;
        jpeg_mem_stream_t stream;
        JRESULT           rc;

        workbuf = (uint8_t *)Malloc(TJPGD_WORKBUF_SIZE);
        if (workbuf == NULL) {
            return OPRT_MALLOC_FAILED;
        }
        memset(&stream, 0, sizeof(stream));
        stream.data = jpeg_data;
        stream.size = jpeg_size;
        stream.pos  = 0;

        rc = jd_prepare(&jd, tjpgd_input_func, workbuf, (size_t)TJPGD_WORKBUF_SIZE, &stream);
        if (rc != JDR_OK) {
            Free(workbuf);
            return OPRT_COM_ERROR;
        }
        if (out->out_width == 0 || out->out_height == 0 ||
            out->out_width > jd.width || out->out_height > jd.height) {
            Free(workbuf);
            return OPRT_INVALID_PARM;
        }

        uint16_t dec_w = 0, dec_h = 0;
        uint8_t  dec_scale = __jpeg_pick_scale(jd.width, jd.height, out->out_width, out->out_height,
                                               &dec_w, &dec_h);
        __jpeg_decode_mutex_ensure();
        if (dec_w == out->out_width && dec_h == out->out_height) {
            tal_mutex_lock(sg_jpeg_decode_mutex);
            s_out_ctx.out_buf    = out->out_buf;
            s_out_ctx.out_width  = out->out_width;
            s_out_ctx.out_height = out->out_height;
            rc                   = jd_decomp(&jd, tjpgd_outfunc_rgb565, dec_scale);
            tal_mutex_unlock(sg_jpeg_decode_mutex);
            Free(workbuf);
            if (rc != JDR_OK) {
                return OPRT_COM_ERROR;
            }
        } else {
            uint32_t tmp_size = (uint32_t)dec_w * dec_h * 2u;
            uint8_t *tmp      = (uint8_t *)Malloc(tmp_size);
            if (tmp == NULL) {
                Free(workbuf);
                return OPRT_MALLOC_FAILED;
            }
            tal_mutex_lock(sg_jpeg_decode_mutex);
            s_out_ctx.out_buf    = tmp;
            s_out_ctx.out_width  = dec_w;
            s_out_ctx.out_height = dec_h;
            rc                   = jd_decomp(&jd, tjpgd_outfunc_rgb565, dec_scale);
            tal_mutex_unlock(sg_jpeg_decode_mutex);
            Free(workbuf);
            if (rc != JDR_OK) {
                Free(tmp);
                return OPRT_COM_ERROR;
            }
            __rgb565_scale_nn(tmp, dec_w, dec_h, out->out_buf, out->out_width, out->out_height);
            Free(tmp);
        }
    }
#endif
    return OPRT_OK;
}

OPERATE_RET tal_image_jpeg_decode_rgb888(const uint8_t *jpeg_data,
                                         uint32_t       jpeg_size,
                                         TAL_IMAGE_JPEG_OUTPUT_T *out)
{
    if (jpeg_data == NULL || out == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (out->out_buf == NULL || out->out_buf_size == 0) {
        return OPRT_INVALID_PARM;
    }

#if defined(ENABLE_LIBJPEGTURBO)
    {
        tjhandle handle;
        int      w, h, subsamp;
        int      ret;

        handle = tjInitDecompress();
        if (handle == NULL) {
            return OPRT_COM_ERROR;
        }
        ret = tjDecompressHeader2(handle, (unsigned char *)jpeg_data, (unsigned long)jpeg_size,
                                 &w, &h, &subsamp);
        if (ret != 0) {
            tjDestroy(handle);
            return OPRT_COM_ERROR;
        }
        if (w <= 0 || h <= 0 || (unsigned int)w != out->out_width || (unsigned int)h != out->out_height) {
            tjDestroy(handle);
            return OPRT_INVALID_PARM;
        }
        ret = tjDecompress2(handle, jpeg_data, (unsigned long)jpeg_size,
                           out->out_buf, w, 0, h, TJPF_RGB, 0);
        tjDestroy(handle);
        if (ret != 0) {
            return OPRT_COM_ERROR;
        }
    }
#else
    {
        JDEC              jd;
        uint8_t          *workbuf;
        jpeg_mem_stream_t stream;
        JRESULT           rc;

        workbuf = (uint8_t *)Malloc(TJPGD_WORKBUF_SIZE);
        if (workbuf == NULL) {
            return OPRT_MALLOC_FAILED;
        }
        memset(&stream, 0, sizeof(stream));
        stream.data = jpeg_data;
        stream.size = jpeg_size;
        stream.pos  = 0;

        rc = jd_prepare(&jd, tjpgd_input_func, workbuf, (size_t)TJPGD_WORKBUF_SIZE, &stream);
        if (rc != JDR_OK) {
            Free(workbuf);
            return OPRT_COM_ERROR;
        }
        if (out->out_width == 0 || out->out_height == 0 ||
            out->out_width > jd.width || out->out_height > jd.height) {
            Free(workbuf);
            return OPRT_INVALID_PARM;
        }

        uint16_t dec_w = 0, dec_h = 0;
        uint8_t  dec_scale = __jpeg_pick_scale(jd.width, jd.height, out->out_width, out->out_height,
                                               &dec_w, &dec_h);
        __jpeg_decode_mutex_ensure();
        if (dec_w == out->out_width && dec_h == out->out_height) {
            tal_mutex_lock(sg_jpeg_decode_mutex);
            s_out_ctx.out_buf    = out->out_buf;
            s_out_ctx.out_width  = out->out_width;
            s_out_ctx.out_height = out->out_height;
            rc                   = jd_decomp(&jd, tjpgd_outfunc_rgb888, dec_scale);
            tal_mutex_unlock(sg_jpeg_decode_mutex);
            Free(workbuf);
            if (rc != JDR_OK) {
                return OPRT_COM_ERROR;
            }
        } else {
            uint32_t tmp_size = (uint32_t)dec_w * dec_h * 3u;
            uint8_t *tmp      = (uint8_t *)Malloc(tmp_size);
            if (tmp == NULL) {
                Free(workbuf);
                return OPRT_MALLOC_FAILED;
            }
            tal_mutex_lock(sg_jpeg_decode_mutex);
            s_out_ctx.out_buf    = tmp;
            s_out_ctx.out_width  = dec_w;
            s_out_ctx.out_height = dec_h;
            rc                   = jd_decomp(&jd, tjpgd_outfunc_rgb888, dec_scale);
            tal_mutex_unlock(sg_jpeg_decode_mutex);
            Free(workbuf);
            if (rc != JDR_OK) {
                Free(tmp);
                return OPRT_COM_ERROR;
            }
            __rgb888_scale_nn(tmp, dec_w, dec_h, out->out_buf, out->out_width, out->out_height);
            Free(tmp);
        }
    }
#endif
    return OPRT_OK;
}

OPERATE_RET tal_image_jpeg_decode_gray(const uint8_t *jpeg_data,
                                       uint32_t       jpeg_size,
                                       TAL_IMAGE_JPEG_OUTPUT_T *out)
{
    if (jpeg_data == NULL || out == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (out->out_buf == NULL || out->out_buf_size == 0) {
        return OPRT_INVALID_PARM;
    }

#if defined(ENABLE_LIBJPEGTURBO)
    {
        tjhandle handle;
        int      w, h, subsamp;
        int      ret;

        handle = tjInitDecompress();
        if (handle == NULL) {
            return OPRT_COM_ERROR;
        }
        ret = tjDecompressHeader2(handle, (unsigned char *)jpeg_data, (unsigned long)jpeg_size,
                                 &w, &h, &subsamp);
        if (ret != 0) {
            tjDestroy(handle);
            return OPRT_COM_ERROR;
        }
        if (w <= 0 || h <= 0 ||
            out->out_width  == 0 || out->out_width  > (unsigned int)w ||
            out->out_height == 0 || out->out_height > (unsigned int)h) {
            tjDestroy(handle);
            return OPRT_INVALID_PARM;
        }
        if ((unsigned int)w == out->out_width && (unsigned int)h == out->out_height) {
            ret = tjDecompress2(handle, jpeg_data, (unsigned long)jpeg_size,
                               out->out_buf, w, 0, h, TJPF_GRAY, 0);
            tjDestroy(handle);
            if (ret != 0) {
                return OPRT_COM_ERROR;
            }
        } else {
            /* Decode to full gray, then scale down */
            uint32_t full_size = (uint32_t)w * (uint32_t)h;
            uint8_t *tmp = (uint8_t *)Malloc(full_size);
            if (tmp == NULL) {
                tjDestroy(handle);
                return OPRT_MALLOC_FAILED;
            }
            ret = tjDecompress2(handle, jpeg_data, (unsigned long)jpeg_size,
                               tmp, w, 0, h, TJPF_GRAY, 0);
            tjDestroy(handle);
            if (ret != 0) {
                Free(tmp);
                return OPRT_COM_ERROR;
            }
            __gray_scale_nn(tmp, (uint16_t)w, (uint16_t)h,
                            out->out_buf, out->out_width, out->out_height);
            Free(tmp);
        }
    }
#else
    {
        JDEC              jd;
        uint8_t          *workbuf;
        jpeg_mem_stream_t stream;
        JRESULT           rc;

        workbuf = (uint8_t *)Malloc(TJPGD_WORKBUF_SIZE);
        if (workbuf == NULL) {
            return OPRT_MALLOC_FAILED;
        }
        memset(&stream, 0, sizeof(stream));
        stream.data = jpeg_data;
        stream.size = jpeg_size;
        stream.pos  = 0;

        rc = jd_prepare(&jd, tjpgd_input_func, workbuf, (size_t)TJPGD_WORKBUF_SIZE, &stream);
        if (rc != JDR_OK) {
            Free(workbuf);
            return OPRT_COM_ERROR;
        }
        if (out->out_width  == 0 || out->out_width  > jd.width ||
            out->out_height == 0 || out->out_height > jd.height) {
            Free(workbuf);
            return OPRT_INVALID_PARM;
        }

        /* Find the largest power-of-2 downscale where decoded size >= target */
        uint8_t  scale = 0;
        uint16_t dec_w = jd.width;
        uint16_t dec_h = jd.height;
        while (scale < 3 &&
               (dec_w >> 1u) >= out->out_width &&
               (dec_h >> 1u) >= out->out_height) {
            scale++;
            dec_w = (uint16_t)(dec_w >> 1u);
            dec_h = (uint16_t)(dec_h >> 1u);
        }

        __jpeg_decode_mutex_ensure();
        if (dec_w == out->out_width && dec_h == out->out_height) {
            /* Exact match at this scale — decode directly into output */
            tal_mutex_lock(sg_jpeg_decode_mutex);
            s_out_ctx.out_buf    = out->out_buf;
            s_out_ctx.out_width  = out->out_width;
            s_out_ctx.out_height = out->out_height;
            rc = jd_decomp(&jd, tjpgd_outfunc_gray, scale);
            tal_mutex_unlock(sg_jpeg_decode_mutex);
            Free(workbuf);
            if (rc != JDR_OK) {
                return OPRT_COM_ERROR;
            }
        } else {
            /* Decode to power-of-2 size, then nearest-neighbor scale to target */
            uint32_t tmp_size = (uint32_t)dec_w * dec_h;
            uint8_t *tmp = (uint8_t *)Malloc(tmp_size);
            if (tmp == NULL) {
                Free(workbuf);
                return OPRT_MALLOC_FAILED;
            }
            tal_mutex_lock(sg_jpeg_decode_mutex);
            s_out_ctx.out_buf    = tmp;
            s_out_ctx.out_width  = dec_w;
            s_out_ctx.out_height = dec_h;
            rc = jd_decomp(&jd, tjpgd_outfunc_gray, scale);
            tal_mutex_unlock(sg_jpeg_decode_mutex);
            Free(workbuf);
            if (rc != JDR_OK) {
                Free(tmp);
                return OPRT_COM_ERROR;
            }
            __gray_scale_nn(tmp, dec_w, dec_h,
                            out->out_buf, out->out_width, out->out_height);
            Free(tmp);
        }
    }
#endif
    return OPRT_OK;
}

/* JPEG DCT quantization leaves +-15-20 noise on flat regions; error-diffusion
 * dithering would diffuse that noise until it flips a pixel, producing
 * visible dot rows. Snapping near-extreme pixels to their extremes first
 * makes the diffused error zero. Only the error-diffusion methods need this --
 * Threshold/Bayer/Adaptive/Otsu make an independent per-pixel decision, and
 * clamping first would distort Adaptive/Otsu's own histogram/mean. */
static int __jpeg_should_clamp_noise(TAL_IMAGE_MONO_METHOD_E method)
{
    return (method == TAL_IMAGE_MONO_MTH_FLOYD_STEINBERG) ||
           (method == TAL_IMAGE_MONO_MTH_STUCKI) ||
           (method == TAL_IMAGE_MONO_MTH_JARVIS) ||
           (method == TAL_IMAGE_MONO_MTH_EDGE_ATKINSON) ||
           (method == TAL_IMAGE_MONO_MTH_GAMMA_SERPENTINE);
}

static void __jpeg_clamp_noise(uint8_t *gray_buf, uint16_t width, uint16_t height, uint8_t threshold)
{
    int16_t thr = (int16_t)threshold;
    int16_t white_clamp = thr + (255 - thr) / 3; /* ~85% of way to white */
    int16_t black_clamp = thr / 3;               /* ~33% of way to black */
    uint32_t total = (uint32_t)width * height;

    for (uint32_t i = 0; i < total; i++) {
        int16_t px = (int16_t)gray_buf[i];
        if (px >= white_clamp) {
            px = 255;
        } else if (px <= black_clamp) {
            px = 0;
        }
        gray_buf[i] = (uint8_t)px;
    }
}

OPERATE_RET tal_image_jpeg_decode_bitmap(const uint8_t *jpeg_data,
                                          uint32_t       jpeg_size,
                                          TAL_IMAGE_JPEG_OUTPUT_T *out,
                                          TAL_IMAGE_MONO_METHOD_E method,
                                          uint8_t        threshold)
{
    if (jpeg_data == NULL || out == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (out->out_buf == NULL || out->out_buf_size == 0) {
        return OPRT_INVALID_PARM;
    }
    if (method >= TAL_IMAGE_MONO_MTH_COUNT) {
        return OPRT_INVALID_PARM;
    }

    uint16_t w = out->out_width;
    uint16_t h = out->out_height;
    uint32_t bytes_per_line = ((uint32_t)w + 7u) / 8u;
    uint32_t bmp_need = bytes_per_line * h;

    if (out->out_buf_size < bmp_need) {
        return OPRT_BUFFER_NOT_ENOUGH;
    }

    uint32_t gray_size = (uint32_t)w * h;
    uint8_t *gray_buf = (uint8_t *)Malloc(gray_size);
    if (gray_buf == NULL) {
        return OPRT_MALLOC_FAILED;
    }

    TAL_IMAGE_JPEG_OUTPUT_T gray_out = {
        .out_buf      = gray_buf,
        .out_buf_size = gray_size,
        .out_width    = w,
        .out_height   = h,
    };
    OPERATE_RET rt = tal_image_jpeg_decode_gray(jpeg_data, jpeg_size, &gray_out);
    if (rt != OPRT_OK) {
        Free(gray_buf);
        return rt;
    }

    if (__jpeg_should_clamp_noise(method)) {
        __jpeg_clamp_noise(gray_buf, w, h, threshold);
    }

    uint32_t scratch_size = tal_image_dither_scratch_size(method, w);
    void *scratch = NULL;
    if (scratch_size > 0) {
        scratch = Malloc(scratch_size);
        if (!scratch) {
            Free(gray_buf);
            return OPRT_MALLOC_FAILED;
        }
    }

    int dr = tal_image_dither_gray_to_binary(gray_buf, w, h, out->out_buf, out->out_buf_size,
                                              method, threshold, 0 /* printer: bit=1->black */,
                                              scratch, scratch_size);

    if (scratch) Free(scratch);
    Free(gray_buf);

    return (dr == 0) ? OPRT_OK : OPRT_COM_ERROR;
}
