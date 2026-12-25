/** @file ai_video_input.c
 * @brief YUV preview and camera-component snapshots.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */
#include "tal_api.h"
#include "tdl_camera_manage.h"
#include "ai_video_input.h"
#include <string.h>

static TDL_CAMERA_HANDLE_T sg_camera_hdl;
static const char        *sg_device_name = COMP_AI_VIDEO_DEVICE_NAME;
static AI_VIDEO_FLUSH_CB   sg_disp_flush_cb;
static bool                sg_is_disp_started;

static OPERATE_RET __get_raw_frame_cb(TDL_CAMERA_HANDLE_T camera, TDL_CAMERA_FRAME_HANDLE_T frame)
{
    AI_VIDEO_FLUSH_CB cb;
    (void)camera;
    TAL_ENTER_CRITICAL();
    cb = sg_is_disp_started ? sg_disp_flush_cb : NULL;
    TAL_EXIT_CRITICAL();
    if (cb != NULL) {
        cb(frame);
    }
    return OPRT_OK;
}

OPERATE_RET ai_video_init(void)
{
    TDL_CAMERA_CFG_T cfg = {0};
    OPERATE_RET      rt;
    if (sg_camera_hdl != NULL) {
        return OPRT_OK;
    }
    TDL_CAMERA_HANDLE_T camera = tdl_camera_find_dev(sg_device_name);
    if (camera == NULL) {
        PR_ERR("AI preview camera %s not found", sg_device_name);
        return OPRT_NOT_FOUND;
    }
    cfg.width               = COMP_AI_VIDEO_WIDTH;
    cfg.height              = COMP_AI_VIDEO_HEIGHT;
    cfg.fps                 = COMP_AI_VIDEO_FPS;
    cfg.out_fmt             = TDL_CAMERA_FMT_YUV422;
    cfg.get_frame_handle_cb = __get_raw_frame_cb;
    cfg.defer_start         = true;
    rt                      = tdl_camera_dev_open(camera, &cfg);
    if (rt == OPRT_OK) {
        sg_camera_hdl = camera;
        PR_NOTICE("AI preview %s opened: %ux%u YUV422 @ %u fps", sg_device_name, cfg.width, cfg.height,
                  cfg.fps);
    }
    return rt;
}

OPERATE_RET ai_video_deinit(void)
{
    OPERATE_RET rt = OPRT_OK;
    ai_video_stop();
    if (sg_camera_hdl != NULL) {
        rt            = tdl_camera_dev_close(sg_camera_hdl);
        sg_camera_hdl = NULL;
    }
    return rt;
}

/* Return the camera device currently selected for preview. */
const char *ai_video_get_device(void)
{
    return sg_device_name;
}

/* Switch between the registered camera devices. Reopens the preview when it
 * is already running; the flush callback is preserved. */
OPERATE_RET ai_video_set_device(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return OPRT_INVALID_PARM;
    }
    if (strcmp(name, sg_device_name) == 0) {
        return OPRT_OK;
    }

    bool reopen = (sg_camera_hdl != NULL);
    if (reopen) {
        ai_video_deinit();
    }
    sg_device_name = name;
    if (reopen) {
        return ai_video_init();
    }
    return OPRT_OK;
}

static OPERATE_RET take_photo(TDL_CAMERA_FRAME_HANDLE_T *photo, TDL_CAMERA_PHOTO_TRANSFORM_E transform)
{
    if (photo == NULL) {
        return OPRT_INVALID_PARM;
    }
    *photo = NULL;
#if defined(ENABLE_COMP_AI_VIDEO_PHOTO) && (ENABLE_COMP_AI_VIDEO_PHOTO == 1)
    const TDL_CAMERA_PHOTO_CFG_T cfg = {.quality = COMP_AI_VIDEO_PHOTO_QUALITY, .transform = transform};
    if (sg_camera_hdl == NULL) {
        return OPRT_RESOURCE_NOT_READY;
    }
    return tdl_camera_take_photo(sg_camera_hdl, &cfg, photo);
#else
    (void)transform;
    return OPRT_NOT_SUPPORTED;
#endif
}

OPERATE_RET ai_video_take_photo(TDL_CAMERA_FRAME_HANDLE_T *photo)
{
    return take_photo(photo, TDL_CAMERA_PHOTO_NORMAL);
}

/* Some platforms map PSRAM so that only aligned word access is legal, while
 * album/upload/decoder code reads JPEG bytes one at a time. Hand them an owned
 * copy instead, which also keeps the data valid after the frame is released.
 */
OPERATE_RET ai_video_photo_acquire(TDL_CAMERA_FRAME_HANDLE_T photo, AI_VIDEO_IMAGE_T *image)
{
    TDL_CAMERA_FRAME_INFO_T info;
    OPERATE_RET             rt;
    if (image == NULL) {
        return OPRT_INVALID_PARM;
    }
    image->data = NULL;
    image->len  = 0U;
    rt    = tdl_camera_frame_get_info(photo, &info);
    if (rt != OPRT_OK || info.fmt != TUYA_FRAME_FMT_JPEG || info.data_len == 0U) {
        return OPRT_INVALID_PARM;
    }
    uint8_t *copy = tal_malloc(info.data_len);
    if (copy == NULL) {
        return OPRT_MALLOC_FAILED;
    }
    rt = tdl_camera_frame_read(photo, 0U, copy, info.data_len);
    if (rt != OPRT_OK) {
        tal_free(copy);
        return rt;
    }
    image->data = copy;
    image->len  = info.data_len;
    return OPRT_OK;
}

OPERATE_RET ai_video_get_jpeg_frame(AI_VIDEO_IMAGE_T *image)
{
    return ai_video_get_jpeg_frame_ex(image, TDL_CAMERA_PHOTO_NORMAL);
}

OPERATE_RET ai_video_get_jpeg_frame_ex(AI_VIDEO_IMAGE_T *image, TDL_CAMERA_PHOTO_TRANSFORM_E transform)
{
    TDL_CAMERA_FRAME_HANDLE_T photo = NULL;
    OPERATE_RET               rt;
    if (image == NULL) {
        return OPRT_INVALID_PARM;
    }
    image->data = NULL;
    image->len  = 0U;
    rt    = take_photo(&photo, transform);
    if (rt == OPRT_OK) {
        rt = ai_video_photo_acquire(photo, image);
        tdl_camera_frame_release(photo);
    }
    return rt;
}

OPERATE_RET ai_video_photo_release(AI_VIDEO_IMAGE_T *image)
{
    if (image == NULL) {
        return OPRT_INVALID_PARM;
    }
    tal_free(image->data);
    image->data = NULL;
    image->len  = 0U;
    return OPRT_OK;
}

OPERATE_RET ai_video_start(void)
{
    OPERATE_RET rt;

    if (sg_camera_hdl == NULL) {
        return OPRT_RESOURCE_NOT_READY;
    }

    TAL_ENTER_CRITICAL();
    sg_is_disp_started = true;
    TAL_EXIT_CRITICAL();
    rt = tdl_camera_dev_start(sg_camera_hdl);
    if (rt != OPRT_OK) {
        TAL_ENTER_CRITICAL();
        sg_is_disp_started = false;
        TAL_EXIT_CRITICAL();
    }
    return rt;
}

OPERATE_RET ai_video_stop(void)
{
    TAL_ENTER_CRITICAL();
    sg_is_disp_started = false;
    TAL_EXIT_CRITICAL();
    if (sg_camera_hdl == NULL) {
        return OPRT_OK;
    }
    return tdl_camera_dev_stop(sg_camera_hdl);
}

OPERATE_RET ai_video_set_yuv_frame_flush_cb(AI_VIDEO_FLUSH_CB cb)
{
    TAL_ENTER_CRITICAL();
    sg_disp_flush_cb = cb;
    TAL_EXIT_CRITICAL();
    return OPRT_OK;
}
