/**
 * @file tal_image_yuv422_to_rgb.c
 * @brief YUV422 to RGB color space conversion implementation.
 *
 * This file provides functions for converting YUV422 format images to RGB565
 * and RGB888 formats, with support for hardware acceleration via DMA2D when available.
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 *
 */
#include <string.h>
#include "tuya_cloud_types.h"
#include "tal_log.h"
#if defined(ENABLE_DMA2D) && (ENABLE_DMA2D == 1)
#include "tal_dma2d.h"
#endif
#include "tkl_memory.h"

#include "tal_image_yuv422_to_rgb.h"

/***********************************************************
************************macro define************************
***********************************************************/
#define TAL_IMAGE_DMA2D_TIMEOUT_MS      2000

/***********************************************************
***********************typedef define***********************
***********************************************************/


/***********************************************************
***********************variable define**********************
***********************************************************/
#if defined(ENABLE_DMA2D) && (ENABLE_DMA2D == 1)
static TAL_DMA2D_HANDLE_T sg_disp_dma2d_hdl = NULL;
#endif

/***********************************************************
***********************function define**********************
***********************************************************/
#if defined(ENABLE_DMA2D) && (ENABLE_DMA2D == 1)
static OPERATE_RET __dma2d_convert_yuv422(TAL_IMAGE_YUV422_TO_RGB_T *conv_cfg, bool rgb565,
                                         uint16_t left, uint16_t top, uint16_t dst_pitch)
{
    OPERATE_RET rt = OPRT_OK;
    TKL_DMA2D_FRAME_INFO_T in_frame = {0};
    TKL_DMA2D_FRAME_INFO_T out_frame = {0};

    if (NULL == sg_disp_dma2d_hdl) {
        TUYA_CALL_ERR_RETURN(tal_dma2d_init(&sg_disp_dma2d_hdl));
    }

    in_frame.type  = TUYA_FRAME_FMT_YUV422;
    in_frame.width  = conv_cfg->in_width;
    in_frame.height = conv_cfg->in_height;
    in_frame.pbuf   = conv_cfg->in_buf;
    in_frame.axis.x_axis = left;
    in_frame.axis.y_axis = top;

    out_frame.type  = rgb565 ? TUYA_FRAME_FMT_RGB565 : TUYA_FRAME_FMT_RGB888;
    out_frame.width  = dst_pitch;
    out_frame.height = conv_cfg->out_height;
    out_frame.pbuf   = conv_cfg->out_buf;

    in_frame.width_cp  =  (conv_cfg->in_width <= conv_cfg->out_width) ? conv_cfg->in_width : conv_cfg->out_width;
    in_frame.height_cp =  (conv_cfg->in_height <= conv_cfg->out_height) ? conv_cfg->in_height : conv_cfg->out_height;

#if defined(TKL_DMA2D_HAS_CONVERT_YUV422)
    rt = tal_dma2d_convert_yuv422(sg_disp_dma2d_hdl, &in_frame, &out_frame, conv_cfg->in_order);
#else
    rt = tal_dma2d_convert(sg_disp_dma2d_hdl, &in_frame, &out_frame);
#endif
    if (rt != OPRT_OK) {
        return rt;
    }
    return tal_dma2d_wait_finish(sg_disp_dma2d_hdl, TAL_IMAGE_DMA2D_TIMEOUT_MS);
}
#endif

/**
 * @brief Software implementation: Convert YUV422 (UYVY format) to RGB565
 * @param conv_cfg Conversion configuration
 * @return OPRT_OK on success
 * 
 * YUV422 format: U0 Y0 V0 Y1 U2 Y2 V2 Y3 ...
 * Each 4 bytes represent 2 pixels
 * Conversion formula:
 *   R = Y + 1.402 * (V - 128)
 *   G = Y - 0.344 * (U - 128) - 0.714 * (V - 128)
 *   B = Y + 1.772 * (U - 128)
 */
static OPERATE_RET __sw_convert_yuv422_to_rgb565(TAL_IMAGE_YUV422_TO_RGB_T *conv_cfg)
{
    if (conv_cfg == NULL || conv_cfg->in_buf == NULL || conv_cfg->out_buf == NULL) {
        return OPRT_INVALID_PARM;
    }

    uint16_t width  = (conv_cfg->in_width <= conv_cfg->out_width) ? conv_cfg->in_width : conv_cfg->out_width;
    uint16_t height = (conv_cfg->in_height <= conv_cfg->out_height) ? conv_cfg->in_height : conv_cfg->out_height;
    uint16_t out_stride = conv_cfg->out_width * 2; /* RGB565: 2 bytes per pixel */

    const uint8_t *yuv_ptr = conv_cfg->in_buf;
    uint16_t *rgb_ptr = (uint16_t *)conv_cfg->out_buf;
    uint16_t in_stride = conv_cfg->in_width * 2; /* YUV422: 2 bytes per pixel */
    const bool is_yuyv = (conv_cfg->in_order == TUYA_YUV422_YUYV);

    for (uint16_t y = 0; y < height; y++) {
        const uint8_t *yuv_row = yuv_ptr;
        uint16_t *rgb_row = rgb_ptr;
        
        for (uint16_t x = 0; x < width; x += 2) {
            uint8_t y0, u0, y1, v0;
            if (is_yuyv) {
                y0 = yuv_row[0]; u0 = yuv_row[1]; y1 = yuv_row[2]; v0 = yuv_row[3];
            } else {
                u0 = yuv_row[0]; y0 = yuv_row[1]; v0 = yuv_row[2]; y1 = yuv_row[3];
            }
            yuv_row += 4;

            /* Convert first pixel (Y0, U0, V0) */
            int32_t c0 = y0 - 16;
            int32_t d  = u0 - 128;
            int32_t e  = v0 - 128;

            int32_t r0 = (298 * c0 + 409 * e + 128) >> 8;
            int32_t g0 = (298 * c0 - 100 * d - 208 * e + 128) >> 8;
            int32_t b0 = (298 * c0 + 516 * d + 128) >> 8;

            /* Clamp to [0, 255] */
            r0 = (r0 < 0) ? 0 : (r0 > 255) ? 255 : r0;
            g0 = (g0 < 0) ? 0 : (g0 > 255) ? 255 : g0;
            b0 = (b0 < 0) ? 0 : (b0 > 255) ? 255 : b0;

            /* Convert to RGB565: RRRRR GGGGGG BBBBB */
            uint16_t rgb0 = ((r0 >> 3) << 11) | ((g0 >> 2) << 5) | (b0 >> 3);

            /* Convert second pixel (Y1, U0, V0) - reuse same U and V */
            int32_t c1 = y1 - 16;
            int32_t r1 = (298 * c1 + 409 * e + 128) >> 8;
            int32_t g1 = (298 * c1 - 100 * d - 208 * e + 128) >> 8;
            int32_t b1 = (298 * c1 + 516 * d + 128) >> 8;

            /* Clamp to [0, 255] */
            r1 = (r1 < 0) ? 0 : (r1 > 255) ? 255 : r1;
            g1 = (g1 < 0) ? 0 : (g1 > 255) ? 255 : g1;
            b1 = (b1 < 0) ? 0 : (b1 > 255) ? 255 : b1;

            /* Convert to RGB565 */
            uint16_t rgb1 = ((r1 >> 3) << 11) | ((g1 >> 2) << 5) | (b1 >> 3);

            /* Write output pixels */
            if (x < width) {
                rgb_row[x] = rgb0;
            }
            if (x + 1 < width) {
                rgb_row[x + 1] = rgb1;
            }
        }
        /* Move to next row */
        yuv_ptr += in_stride;
        rgb_ptr = (uint16_t *)((uint8_t *)rgb_ptr + out_stride);
    }

    return OPRT_OK;
}

/**
 * @brief Software implementation: Convert YUV422 (UYVY format) to RGB888
 * @param conv_cfg Conversion configuration
 * @return OPRT_OK on success
 */
static OPERATE_RET __sw_convert_yuv422_to_rgb888(TAL_IMAGE_YUV422_TO_RGB_T *conv_cfg)
{
    if (conv_cfg == NULL || conv_cfg->in_buf == NULL || conv_cfg->out_buf == NULL) {
        return OPRT_INVALID_PARM;
    }

    uint16_t width  = (conv_cfg->in_width <= conv_cfg->out_width) ? conv_cfg->in_width : conv_cfg->out_width;
    uint16_t height = (conv_cfg->in_height <= conv_cfg->out_height) ? conv_cfg->in_height : conv_cfg->out_height;
    uint16_t out_stride = conv_cfg->out_width * 3; /* RGB888: 3 bytes per pixel */

    const uint8_t *yuv_ptr = conv_cfg->in_buf;
    uint8_t *rgb_ptr = conv_cfg->out_buf;
    uint16_t in_stride = conv_cfg->in_width * 2; /* YUV422: 2 bytes per pixel */
    const bool is_yuyv = (conv_cfg->in_order == TUYA_YUV422_YUYV);

    for (uint16_t y = 0; y < height; y++) {
        const uint8_t *yuv_row = yuv_ptr;
        uint8_t *rgb_row = rgb_ptr;
        
        for (uint16_t x = 0; x < width; x += 2) {
            uint8_t y0, u0, y1, v0;
            if (is_yuyv) {
                y0 = yuv_row[0]; u0 = yuv_row[1]; y1 = yuv_row[2]; v0 = yuv_row[3];
            } else {
                u0 = yuv_row[0]; y0 = yuv_row[1]; v0 = yuv_row[2]; y1 = yuv_row[3];
            }
            yuv_row += 4;

            /* Convert first pixel (Y0, U0, V0) */
            int32_t c0 = y0 - 16;
            int32_t d  = u0 - 128;
            int32_t e  = v0 - 128;

            int32_t r0 = (298 * c0 + 409 * e + 128) >> 8;
            int32_t g0 = (298 * c0 - 100 * d - 208 * e + 128) >> 8;
            int32_t b0 = (298 * c0 + 516 * d + 128) >> 8;

            /* Clamp to [0, 255] */
            r0 = (r0 < 0) ? 0 : (r0 > 255) ? 255 : r0;
            g0 = (g0 < 0) ? 0 : (g0 > 255) ? 255 : g0;
            b0 = (b0 < 0) ? 0 : (b0 > 255) ? 255 : b0;

            /* Convert second pixel (Y1, U0, V0) - reuse same U and V */
            int32_t c1 = y1 - 16;
            int32_t r1 = (298 * c1 + 409 * e + 128) >> 8;
            int32_t g1 = (298 * c1 - 100 * d - 208 * e + 128) >> 8;
            int32_t b1 = (298 * c1 + 516 * d + 128) >> 8;

            /* Clamp to [0, 255] */
            r1 = (r1 < 0) ? 0 : (r1 > 255) ? 255 : r1;
            g1 = (g1 < 0) ? 0 : (g1 > 255) ? 255 : g1;
            b1 = (b1 < 0) ? 0 : (b1 > 255) ? 255 : b1;

            /* Write output pixels (RGB888 format: R G B) */
            if (x < width) {
                rgb_row[x * 3 + 0] = (uint8_t)r0;
                rgb_row[x * 3 + 1] = (uint8_t)g0;
                rgb_row[x * 3 + 2] = (uint8_t)b0;
            }
            if (x + 1 < width) {
                rgb_row[(x + 1) * 3 + 0] = (uint8_t)r1;
                rgb_row[(x + 1) * 3 + 1] = (uint8_t)g1;
                rgb_row[(x + 1) * 3 + 2] = (uint8_t)b1;
            }
        }
        /* Move to next row */
        yuv_ptr += in_stride;
        rgb_ptr += out_stride;
    }

    return OPRT_OK;
}

#if defined(TKL_SYSTEM_PSRAM_ALIGNMENT)
/* A rejected layout may reside in memory that requires word accesses.
 * Keep pixel operations local and let the platform handle buffer access. */
static OPERATE_RET __convert_buffered(TAL_IMAGE_YUV422_TO_RGB_T *cfg, bool rgb565, uint32_t dst_stride)
{
    enum { CHUNK = 32 };
    uint16_t input[CHUNK], output[CHUNK * 3 / 2];
    unsigned width = cfg->in_width < cfg->out_width ? cfg->in_width : cfg->out_width;
    unsigned height = cfg->in_height < cfg->out_height ? cfg->in_height : cfg->out_height;
    unsigned bpp = rgb565 ? 2U : 3U;
    TAL_IMAGE_YUV422_TO_RGB_T part = *cfg;

    if ((cfg->in_width & 1U) != 0U) {
        return OPRT_INVALID_PARM;
    }
    part.in_buf = (uint8_t *)input;
    part.out_buf = (uint8_t *)output;
    part.in_height = part.out_height = 1;
    for (unsigned y = 0; y < height; y++) {
        for (unsigned x = 0; x < width; x += CHUNK) {
            unsigned n = width - x < CHUNK ? width - x : CHUNK;
            part.in_width = (n + 1U) & ~1U;
            part.out_width = n;
            if (!tkl_system_memcpy(input, cfg->in_buf + (y * cfg->in_width + x) * 2U, part.in_width * 2U)) {
                return OPRT_COM_ERROR;
            }
            OPERATE_RET rt = rgb565 ? __sw_convert_yuv422_to_rgb565(&part) : __sw_convert_yuv422_to_rgb888(&part);
            if (rt != OPRT_OK) {
                return rt;
            }
            if (!tkl_system_memcpy(cfg->out_buf + y * dst_stride + x * bpp, output, n * bpp)) {
                return OPRT_COM_ERROR;
            }
        }
    }
    return OPRT_OK;
}
#endif

OPERATE_RET tal_image_convert_yuv422_region_to_rgb565(TAL_IMAGE_YUV422_TO_RGB_T *cfg, uint16_t left,
                                                      uint16_t top, uint32_t dst_stride)
{
    if (!cfg || !cfg->in_buf || !cfg->out_buf || !cfg->out_width || !cfg->out_height ||
        ((left | cfg->in_width | cfg->out_width | dst_stride) & 1U) ||
        left + cfg->out_width > cfg->in_width || top + cfg->out_height > cfg->in_height ||
        dst_stride < cfg->out_width * 2U || dst_stride / 2U > UINT16_MAX ||
        dst_stride > UINT32_MAX / cfg->out_height || cfg->in_width * 2U > UINT32_MAX / cfg->in_height ||
        (cfg->in_order != TUYA_YUV422_UYVY && cfg->in_order != TUYA_YUV422_YUYV)) {
        return OPRT_INVALID_PARM;
    }
#if defined(ENABLE_DMA2D) && ENABLE_DMA2D
#if !defined(TKL_DMA2D_HAS_CONVERT_YUV422)
    if (cfg->in_order == TUYA_YUV422_YUYV)
#endif
    {
        OPERATE_RET rt = __dma2d_convert_yuv422(cfg, true, left, top, dst_stride / 2U);
        if (rt != OPRT_NOT_SUPPORTED) {
            return rt;
        }
    }
#endif
    TAL_IMAGE_YUV422_TO_RGB_T part = *cfg;
    part.in_buf += ((uint32_t)top * cfg->in_width + left) * 2U;
#if defined(TKL_SYSTEM_PSRAM_ALIGNMENT)
    return __convert_buffered(&part, true, dst_stride);
#else
    part.in_height = part.out_height = 1;
    part.in_width = part.out_width;
    for (uint32_t y = 0; y < cfg->out_height; ++y) {
        part.in_buf = cfg->in_buf + ((top + y) * cfg->in_width + left) * 2U;
        part.out_buf = cfg->out_buf + y * dst_stride;
        OPERATE_RET rt = __sw_convert_yuv422_to_rgb565(&part);
        if (rt != OPRT_OK) {
            return rt;
        }
    }
    return OPRT_OK;
#endif
}

/**
 * @brief Convert YUV422 to RGB565 format
 * @param conv_cfg Conversion configuration structure
 * @return OPRT_OK on success, error code otherwise
 * 
 * This function will use DMA2D hardware acceleration if available,
 * otherwise falls back to software implementation.
 */
OPERATE_RET tal_image_convert_yuv422_to_rgb565(TAL_IMAGE_YUV422_TO_RGB_T *conv_cfg)
{
    if (conv_cfg == NULL || conv_cfg->in_buf == NULL || conv_cfg->out_buf == NULL) {
        return OPRT_INVALID_PARM;
    }

#if defined(ENABLE_DMA2D) && (ENABLE_DMA2D == 1)
#if !defined(TKL_DMA2D_HAS_CONVERT_YUV422)
    if (conv_cfg->in_order != TUYA_YUV422_YUYV) {
        return __sw_convert_yuv422_to_rgb565(conv_cfg);
    }
#endif
    OPERATE_RET rt = __dma2d_convert_yuv422(conv_cfg, true, 0, 0, conv_cfg->out_width);
    if (rt != OPRT_NOT_SUPPORTED) {
        return rt;
    }
#if defined(TKL_SYSTEM_PSRAM_ALIGNMENT)
    return __convert_buffered(conv_cfg, true, conv_cfg->out_width * 2U);
#endif
#endif
    return __sw_convert_yuv422_to_rgb565(conv_cfg);

}

/**
 * @brief Convert YUV422 to RGB888 format
 * @param conv_cfg Conversion configuration structure
 * @return OPRT_OK on success, error code otherwise
 * 
 * This function will use DMA2D hardware acceleration if available,
 * otherwise falls back to software implementation.
 */
OPERATE_RET tal_image_convert_yuv422_to_rgb888(TAL_IMAGE_YUV422_TO_RGB_T *conv_cfg)
{
    if (conv_cfg == NULL || conv_cfg->in_buf == NULL || conv_cfg->out_buf == NULL) {
        return OPRT_INVALID_PARM;
    }

#if defined(ENABLE_DMA2D) && (ENABLE_DMA2D == 1)
#if !defined(TKL_DMA2D_HAS_CONVERT_YUV422)
    if (conv_cfg->in_order != TUYA_YUV422_YUYV) {
        return __sw_convert_yuv422_to_rgb888(conv_cfg);
    }
#endif
    OPERATE_RET rt = __dma2d_convert_yuv422(conv_cfg, false, 0, 0, conv_cfg->out_width);
    if (rt != OPRT_NOT_SUPPORTED) {
        return rt;
    }
#if defined(TKL_SYSTEM_PSRAM_ALIGNMENT)
    return __convert_buffered(conv_cfg, false, conv_cfg->out_width * 3U);
#endif
#endif
    return __sw_convert_yuv422_to_rgb888(conv_cfg);
}

/**
 * @brief Software implementation: Converts YUV422 format to RGB565 format.
 *
 * @param conv_cfg Pointer to the conversion configuration structure.
 * @return OPERATE_RET Operation result code.
 */
OPERATE_RET tal_image_sw_convert_yuv422_to_rgb565(TAL_IMAGE_YUV422_TO_RGB_T *conv_cfg)
{
    return __sw_convert_yuv422_to_rgb565(conv_cfg);
}

/**
 * @brief Software implementation: Converts YUV422 format to RGB888 format.
 *
 * @param conv_cfg Pointer to the conversion configuration structure.
 * @return OPERATE_RET Operation result code.
 */
OPERATE_RET tal_image_sw_convert_yuv422_to_rgb888(TAL_IMAGE_YUV422_TO_RGB_T *conv_cfg)
{
    return __sw_convert_yuv422_to_rgb888(conv_cfg);
}
