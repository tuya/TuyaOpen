/**
 * @file ai_video_input.h
 * @brief AI video input module header
 *
 * This header file defines the types and functions for AI video input processing,
 * including camera frame capture, JPEG encoding, and video display functionality.
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 *
 */

#ifndef __AI_VIDEO_INPUT_H__
#define __AI_VIDEO_INPUT_H__

#include "tuya_cloud_types.h"
#include "tdl_camera_manage.h"

#ifdef __cplusplus
extern "C" {
#endif

/***********************************************************
************************macro define************************
***********************************************************/

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef void (*AI_VIDEO_FLUSH_CB)(TDL_CAMERA_FRAME_HANDLE_T frame);

/* Owned JPEG whose bytes may be read through a plain uint8_t pointer. */
typedef struct {
    uint8_t *data;
    uint32_t len;
} AI_VIDEO_IMAGE_T;

/***********************************************************
********************function declaration********************
***********************************************************/
/**
@brief Initialize AI video input module
@param vi_cfg Video input configuration
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_video_init(void);
OPERATE_RET ai_video_deinit(void);

/**
@brief Get the camera device name currently used for preview
@return const char* Registered device name
*/
const char *ai_video_get_device(void);

/**
@brief Switch the preview camera device (e.g. front/back). Reopens an
       already-running preview with the new device.
@param name Registered camera device name
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_video_set_device(const char *name);
/* Synchronous snapshot; application worker only. Release with
 * tdl_camera_frame_release(). */
OPERATE_RET ai_video_take_photo(TDL_CAMERA_FRAME_HANDLE_T *photo);

/* Take an owned copy of the snapshot out of the camera component. The result
 * is byte-addressable and stays valid after the snapshot is released, so
 * album/upload/decoder code never touches a camera frame pointer. */
OPERATE_RET ai_video_photo_acquire(TDL_CAMERA_FRAME_HANDLE_T photo, AI_VIDEO_IMAGE_T *image);

/**
@brief Get JPEG frame from camera
@param image Owned image; release with ai_video_photo_release()
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_video_get_jpeg_frame(AI_VIDEO_IMAGE_T *image);
/* Apply the transform to the full image before encoding. Same ownership as ai_video_get_jpeg_frame. */
OPERATE_RET ai_video_get_jpeg_frame_ex(AI_VIDEO_IMAGE_T *image, TDL_CAMERA_PHOTO_TRANSFORM_E transform);

/**
@brief Release an image obtained from ai_video_photo_acquire/ai_video_get_jpeg_frame
@param image Image to release
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_video_photo_release(AI_VIDEO_IMAGE_T *image);

/**
@brief Start video display
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_video_start(void);


OPERATE_RET ai_video_set_yuv_frame_flush_cb(AI_VIDEO_FLUSH_CB cb);

/**
@brief Stop video display
@return OPERATE_RET Operation result
*/
OPERATE_RET ai_video_stop(void);

#ifdef __cplusplus
}
#endif

#endif /* __AI_VIDEO_INPUT_H__ */
