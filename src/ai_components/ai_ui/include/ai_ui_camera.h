/**
 * @file ai_ui_camera.h
 * @brief ai_ui_camera module is used to 
 * @version 0.1
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __AI_UI_CAMERA_H__
#define __AI_UI_CAMERA_H__

#include "tuya_cloud_types.h"
#include "ai_ui_manage.h"

#ifdef __cplusplus
extern "C" {
#endif

/***********************************************************
************************macro define************************
***********************************************************/


/***********************************************************
***********************typedef define***********************
***********************************************************/


/***********************************************************
********************function declaration********************
***********************************************************/
/* Render in SRAM rows and transfer through tkl_system_memcpy to SRAM or mapped PSRAM. */
OPERATE_RET ai_ui_camera_render_rgb565(AI_UI_VIDEO_T *video, uint16_t *dst, uint16_t width, uint16_t height);
/* Center crop without resampling. The output must fit the source and start/end on YUV422 pairs. */
OPERATE_RET ai_ui_camera_crop_rgb565(AI_UI_VIDEO_T *video, uint16_t *dst, uint16_t width, uint16_t height);
/* Same crop with an explicit destination stride in bytes. Padding is left untouched. */
OPERATE_RET ai_ui_camera_crop_rgb565_stride(AI_UI_VIDEO_T *video, uint16_t *dst, uint16_t width,
                                            uint16_t height, uint32_t stride);
OPERATE_RET ai_ui_camera_open(void);

OPERATE_RET ai_ui_camera_flush(AI_UI_VIDEO_T *video);

OPERATE_RET ai_ui_camera_set_thumbnail_jpeg(uint8_t *jpeg, uint32_t len);

OPERATE_RET ai_ui_camera_close(void);

#ifdef __cplusplus
}
#endif

#endif /* __AI_UI_CAMERA_H__ */
