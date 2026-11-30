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

OPERATE_RET ai_ui_camera_render_rgb565(AI_UI_VIDEO_T *video, uint16_t *dst, uint16_t width, uint16_t height)
{
    TDL_CAMERA_FRAME_INFO_T info;
    uint8_t                *work;
    OPERATE_RET             rt = OPRT_OK;
    if (video == NULL || dst == NULL || width == 0U || height == 0U || video->width == 0U || video->height == 0U ||
        (video->width & 1U) != 0U) {
        return OPRT_INVALID_PARM;
    }
    memset(&info, 0, sizeof(info));
    if (video->frame != NULL) {
        rt = tdl_camera_frame_get_info(video->frame, &info);
        if (rt != OPRT_OK || info.fmt != TUYA_FRAME_FMT_YUV422 || info.width != video->width ||
            info.height != video->height) {
            return OPRT_INVALID_PARM;
        }
    } else if (video->yuv422 == NULL) {
        return OPRT_INVALID_PARM;
    } else {
        info.stride = (uint32_t)video->width * 2U;
    }
    work = tal_malloc((uint32_t)video->width * 4U);
    if (work == NULL) {
        return OPRT_MALLOC_FAILED;
    }
    uint16_t *rgb      = (uint16_t *)(work + (uint32_t)video->width * 2U);
    uint32_t  last_row = UINT32_MAX;
    for (uint32_t y = 0U; y < height; ++y) {
        uint32_t sy = y * video->height / height;
        if (sy != last_row) {
            if (video->frame != NULL) {
                rt = tdl_camera_frame_read(video->frame, sy * info.stride, work, (uint32_t)video->width * 2U);
            } else {
                memcpy(work, video->yuv422 + sy * info.stride, (uint32_t)video->width * 2U);
            }
            if (rt != OPRT_OK) {
                break;
            }
            TAL_IMAGE_YUV422_TO_RGB_T conv = {0};
            conv.in_buf                    = work;
            conv.in_width                  = video->width;
            conv.in_height                 = 1U;
            conv.in_order                  = info.yuv_order;
            conv.out_buf                   = (uint8_t *)rgb;
            conv.out_width                 = video->width;
            conv.out_height                = 1U;
            rt                             = tal_image_convert_yuv422_to_rgb565(&conv);
            if (rt != OPRT_OK) {
                break;
            }
            last_row = sy;
        }
        for (uint32_t x = 0U; x < width; ++x) {
            dst[y * width + x] = rgb[x * video->width / width];
        }
    }
    tal_free(work);
    return rt;
}
#endif