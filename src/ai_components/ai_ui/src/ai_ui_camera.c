/**
 * @file ai_ui_camera.c
 * @brief ai_ui_camera module — bridges camera preview with platform UI callbacks.
 * @version 0.1
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"

#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO ==1)
#include "ai_ui_camera.h"
#include "tal_image.h"
#include "tkl_memory.h"
#if defined(ENABLE_DMA2D) && ENABLE_DMA2D
#include "tal_dma2d.h"
#define RGB_ROW_ALIGN DMA2D_DST_ADDR_ALIGN
#else
#define RGB_ROW_ALIGN 4U
#endif

#if defined(ENABLE_IMAGE_ALBUM) && (ENABLE_IMAGE_ALBUM ==1)
#include "ai_ui_image_album.h"
#endif

/***********************************************************
************************macro define************************
***********************************************************/


/***********************************************************
***********************typedef define***********************
***********************************************************/


/***********************************************************
***********************variable define**********************
***********************************************************/
static AI_UI_CAMERA_INTFS_T sg_camera_intfs;

/***********************************************************
***********************function define**********************
***********************************************************/

OPERATE_RET ai_ui_camera_register(AI_UI_CAMERA_INTFS_T *intfs)
{
    TUYA_CHECK_NULL_RETURN(intfs, OPRT_INVALID_PARM);

    memcpy(&sg_camera_intfs, intfs, sizeof(AI_UI_CAMERA_INTFS_T));

    return OPRT_OK;
}

OPERATE_RET ai_ui_camera_open(void)
{
    if (sg_camera_intfs.disp_open) {
        sg_camera_intfs.disp_open();
    }


#if defined(ENABLE_IMAGE_ALBUM) && (ENABLE_IMAGE_ALBUM ==1)
    AI_UI_IMG_T img = {0};
    img.data = NULL;
    OPERATE_RET rt = ai_ui_image_album_get_latest_img(&img);
    if(rt == OPRT_OK) {
        if (sg_camera_intfs.disp_set_thumbnail_jpeg) {
            sg_camera_intfs.disp_set_thumbnail_jpeg(img.data, img.len);
        }
    }else {
        if (sg_camera_intfs.disp_set_thumbnail_jpeg) {
            sg_camera_intfs.disp_set_thumbnail_jpeg(NULL, 0);
        }
    }

    ai_ui_image_album_free_img(&img);
#endif

    return OPRT_OK;
}

OPERATE_RET ai_ui_camera_flush(AI_UI_VIDEO_T *video)
{
    if (NULL == video) {
        return OPRT_INVALID_PARM;
    }

    if (sg_camera_intfs.disp_yuv_flush) {
        sg_camera_intfs.disp_yuv_flush(video);
    }

    return OPRT_OK;
}

OPERATE_RET ai_ui_camera_set_thumbnail_jpeg(uint8_t *jpeg, uint32_t len)
{
    if (NULL == jpeg || 0 == len) {
        return OPRT_INVALID_PARM;
    }

    if (sg_camera_intfs.disp_set_thumbnail_jpeg) {
        sg_camera_intfs.disp_set_thumbnail_jpeg(jpeg, len);
    }

    return OPRT_OK;
}

OPERATE_RET ai_ui_camera_close(void)
{
    if (sg_camera_intfs.disp_close) {
        sg_camera_intfs.disp_close();
    }

    return OPRT_OK;
}

static OPERATE_RET render_rgb565(AI_UI_VIDEO_T *video, uint16_t *dst, uint16_t width, uint16_t height, bool crop, uint32_t stride)
{
    TDL_CAMERA_FRAME_INFO_T info;
    uint8_t                *work;
    OPERATE_RET             rt = OPRT_OK;
    if (video == NULL || dst == NULL || width == 0U || height == 0U || stride < width * 2U ||
        (stride & 1U) || stride > UINT32_MAX / height || video->width == 0U || video->height == 0U ||
        (video->width & 1U) != 0U) {
        return OPRT_INVALID_PARM;
    }
    /* Two adjacent YUV422 pixels share chroma. Keep both crop edges pair-aligned. */
    if (crop && (width > video->width || height > video->height || ((video->width - width) & 3U))) {
        return OPRT_INVALID_PARM;
    }
    const uint32_t left = crop ? (video->width - width) / 2U : 0U;
    const uint32_t top = crop ? (video->height - height) / 2U : 0U;
    const uint16_t input_width = crop ? width : video->width;
    memset(&info, 0, sizeof(info));
    if (video->frame != NULL) {
        rt = tdl_camera_frame_get_info(video->frame, &info);
        if (rt != OPRT_OK || info.fmt != TUYA_FRAME_FMT_YUV422 || info.width != video->width ||
            info.height != video->height || info.stride < (uint32_t)video->width * 2U) {
            return OPRT_INVALID_PARM;
        }
    } else if (video->yuv422 == NULL) {
        return OPRT_INVALID_PARM;
    } else {
        info.stride = (uint32_t)video->width * 2U;
    }
#if defined(ENABLE_DMA2D) && ENABLE_DMA2D
    if (crop && video->frame && !(info.stride & 3U) && info.stride / 2U <= UINT16_MAX &&
        info.height <= info.data_len / info.stride) {
        return tdl_camera_frame_crop_rgb565(video->frame, dst, width, height, stride);
    }
#endif
    /* Reuse the YUV row for scaled pixels once conversion has consumed it. */
    size_t row_bytes = (size_t)width * sizeof(uint16_t);
    size_t input_bytes = (size_t)input_width * 2U;
    size_t scratch_bytes = (input_bytes > row_bytes ? input_bytes : row_bytes);
    work = tal_malloc(scratch_bytes + input_bytes + RGB_ROW_ALIGN - 1U);
    if (work == NULL) {
        return OPRT_MALLOC_FAILED;
    }
    uint16_t *row      = (uint16_t *)work;
    uint16_t *rgb      = (uint16_t *)(((uintptr_t)work + scratch_bytes + RGB_ROW_ALIGN - 1U) &
                                      ~(uintptr_t)(RGB_ROW_ALIGN - 1U));
    uint32_t  last_row = UINT32_MAX;
    for (uint32_t y = 0U; y < height; ++y) {
        uint32_t sy = crop ? top + y : y * video->height / height;
        if (sy != last_row) {
            uint32_t offset = sy * info.stride + left * 2U;
            if (video->frame != NULL) {
                rt = tdl_camera_frame_read(video->frame, offset, work, input_bytes);
            } else if (!tkl_system_memcpy(work, video->yuv422 + offset, input_bytes)) {
                rt = OPRT_COM_ERROR;
            }
            if (rt != OPRT_OK) {
                break;
            }
            TAL_IMAGE_YUV422_TO_RGB_T conv = {0};
            conv.in_buf                    = work;
            conv.in_width                  = input_width;
            conv.in_height                 = 1U;
            conv.in_order                  = info.yuv_order;
            conv.out_buf                   = (uint8_t *)rgb;
            conv.out_width                 = input_width;
            conv.out_height                = 1U;
            rt                             = tal_image_convert_yuv422_to_rgb565(&conv);
            if (rt != OPRT_OK) {
                break;
            }
            if (width != input_width) {
                for (uint32_t x = 0U; x < width; ++x) {
                    row[x] = rgb[x * input_width / width];
                }
            }
            last_row = sy;
        }
        if (!tkl_system_memcpy((uint8_t *)dst + y * stride, width == input_width ? rgb : row, row_bytes)) {
            rt = OPRT_COM_ERROR;
            break;
        }
    }
    tal_free(work);
    return rt;
}

OPERATE_RET ai_ui_camera_render_rgb565(AI_UI_VIDEO_T *video, uint16_t *dst, uint16_t width, uint16_t height)
{
    return render_rgb565(video, dst, width, height, false, width * 2U);
}

OPERATE_RET ai_ui_camera_crop_rgb565(AI_UI_VIDEO_T *video, uint16_t *dst, uint16_t width, uint16_t height)
{
    return render_rgb565(video, dst, width, height, true, width * 2U);
}

OPERATE_RET ai_ui_camera_crop_rgb565_stride(AI_UI_VIDEO_T *video, uint16_t *dst, uint16_t width,
                                            uint16_t height, uint32_t stride)
{
    return render_rgb565(video, dst, width, height, true, stride);
}
#endif
