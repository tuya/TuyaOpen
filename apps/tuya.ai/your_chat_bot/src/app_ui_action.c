/**
 * @file app_ui_action.c
 * @brief app_ui_action module is used to 
 * @version 0.1
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#include "tal_api.h"
#include <string.h>

#if defined(ENABLE_COMP_AI_DISPLAY) && (ENABLE_COMP_AI_DISPLAY == 1)
#include "ai_ui_manage.h"

#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
#include "image_album.h"
#include "ai_picture.h"
#include "ai_picture_input.h"
#endif

#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
#include "ai_video_input.h"
#endif

#if defined(ENABLE_PRINTER) && (ENABLE_PRINTER == 1)
#include "app_printer.h"
#endif

/***********************************************************
************************macro define************************
***********************************************************/


/***********************************************************
***********************typedef define***********************
***********************************************************/
#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
static bool sg_ai_vision_enabled = false;
#endif

/***********************************************************
***********************function define**********************
***********************************************************/
#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
static void __display_camera_yuv_fram(TDL_CAMERA_FRAME_HANDLE_T frame)
{
    TDL_CAMERA_FRAME_INFO_T info;
    if (tdl_camera_frame_get_info(frame, &info) != OPRT_OK) {
        return;
    }
    AI_UI_VIDEO_T video = {0};
    video.width         = info.width;
    video.height        = info.height;
    video.len           = info.data_len;
    video.frame         = frame;
    /* Synchronous UI handling keeps the borrowed frame alive until return. */
    ai_ui_disp_msg_sync(AI_UI_DISP_CAMERA_FLUSH, (uint8_t *)&video, sizeof(video));
}
#endif /* ENABLE_COMP_AI_VIDEO */


static void __app_ui_action_handle(AI_UI_ACTION_E action, uint8_t *data, uint32_t len)
{
    switch (action) {
#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
    case AI_UI_ACT_OPEN_CAMERA: {
        OPERATE_RET rt = ai_video_init();
        if (rt != OPRT_OK) {
            PR_WARN("camera preview unavailable: %d", rt);
            break;
        }
        sg_ai_vision_enabled = false;
        ai_video_set_yuv_frame_flush_cb(__display_camera_yuv_fram);
        ai_video_start();
        ai_ui_disp_msg_sync(AI_UI_DISP_CAMERA_OPEN, NULL, 0);
    } break;

#if defined(ENABLE_COMP_AI_VIDEO_PHOTO) && (ENABLE_COMP_AI_VIDEO_PHOTO == 1)
    case AI_UI_ACT_TAKE_PHOTO: {
        AI_VIDEO_IMAGE_T          jpeg = {0};
        TDL_CAMERA_FRAME_HANDLE_T photo    = NULL;
        OPERATE_RET               rt       = ai_video_take_photo(&photo);
        if (rt == OPRT_OK) {
            rt = ai_video_photo_acquire(photo, &jpeg);
            tdl_camera_frame_release(photo);
        }
        if (rt != OPRT_OK) {
            PR_WARN("take photo failed: %d", rt);
            break;
        }

        if (jpeg.data && jpeg.len) {
#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
            char name[AI_PICTURE_NAME_MAX_LEN + 1] = {0};
            ai_picture_save_to_album(jpeg.data, jpeg.len, NULL, name);
#endif
            if (sg_ai_vision_enabled) {
                /* Close camera so the user sees the AI response in chat */
                ai_video_stop();
                ai_video_set_yuv_frame_flush_cb(NULL);
                ai_ui_disp_msg_sync(AI_UI_DISP_CAMERA_CLOSE, NULL, 0);
#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
                ai_ui_disp_msg(AI_UI_DISP_USER_IMAGE_LINK, (uint8_t *)name, strlen(name));

                ai_picture_input_recognize(jpeg.data, jpeg.len);
#endif
            } else {
                ai_ui_disp_msg_sync(AI_UI_DISP_CAMERA_THUMB, jpeg.data, jpeg.len);
            }

            ai_video_photo_release(&jpeg);
        }
    } break;
#endif

    case AI_UI_ACT_CLOSE_CAMER:
        ai_video_stop();
        ai_video_set_yuv_frame_flush_cb(NULL);
        ai_ui_disp_msg_sync(AI_UI_DISP_CAMERA_CLOSE, NULL, 0);
        break;

    case AI_UI_ACT_CAMERA_AI_ON:
        sg_ai_vision_enabled = true;
        break;

    case AI_UI_ACT_CAMERA_AI_OFF:
        sg_ai_vision_enabled = false;
        break;

    case AI_UI_ACT_SWITCH_CAMERA: {
#if defined(ENABLE_CAMERA_2) && (ENABLE_CAMERA_2 == 1)
        const char *current = ai_video_get_device();
        const char *next    = (current != NULL && strcmp(current, CAMERA_NAME) == 0) ? CAMERA_NAME_2
                                                                                   : CAMERA_NAME;
        /* Pause frame callbacks while the device is closed and reopened. */
        ai_video_set_yuv_frame_flush_cb(NULL);
        OPERATE_RET switch_rt = ai_video_set_device(next);
        if (switch_rt != OPRT_OK && current != NULL) {
            (void)ai_video_set_device(current);
        }
        ai_video_set_yuv_frame_flush_cb(__display_camera_yuv_fram);
        ai_video_start();
        PR_NOTICE("camera switch %s -> %s: %d", current ? current : "?", next, switch_rt);
#else
        PR_WARN("camera switch: only one camera is registered");
#endif
    } break;
#endif /* ENABLE_COMP_AI_VIDEO */

#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
    case AI_UI_ACT_OPEN_ALBUM: {
        char *album_name = ai_picture_get_album_name();
        if (album_name) {
            ai_ui_disp_msg_sync(AI_UI_DISP_ALBUM_OPEN, (uint8_t*)album_name, strlen(album_name));
        }
    } break;

    case AI_UI_ACT_VIEW_PREV_IMG:
        ai_ui_disp_msg_sync(AI_UI_DISP_ALBUM_VIEW_PREV, NULL, 0);
        break;

    case AI_UI_ACT_VIEW_NEXT_IMG:
        ai_ui_disp_msg_sync(AI_UI_DISP_ALBUM_VIEW_NEXT, NULL, 0);
        break;

    case AI_UI_ACT_VIEW_ALL_IMG:
        ai_ui_disp_msg_sync(AI_UI_DISP_ALBUM_VIEW_ALL, NULL, 0);
        break;

    case AI_UI_ACT_DELETE_IMG: {
        char *name = (char *)data;
        if (NULL == name) {
            PR_ERR("image name is null");
            break;
        }
        IMAGE_ALBUM_HANDLE hdl = image_album_find_by_name(ai_picture_get_album_name());
        image_album_delete(hdl, name);
        ai_ui_disp_msg_sync(AI_UI_DISP_ALBUM_RELOAD, NULL, 0);
    } break;

    case AI_UI_ACT_BATCH_DELETE_IMG: {
        if (NULL == data || len < sizeof(AI_UI_BATCH_DELETE_T)) {
            break;
        }
        IMAGE_ALBUM_HANDLE hdl = image_album_find_by_name(ai_picture_get_album_name());
        if (NULL == hdl) {
            PR_ERR("album not found for batch delete");
            break;
        }
        AI_UI_BATCH_DELETE_T *batch = (AI_UI_BATCH_DELETE_T *)data;
        uint32_t i;
        for (i = 0; i < batch->count && i < AI_UI_BATCH_DELETE_MAX; i++) {
            image_album_delete(hdl, batch->names[i]);
        }
    } break;

    case AI_UI_ACT_CLOSE_ALBUM:
        ai_ui_disp_msg_sync(AI_UI_DISP_ALBUM_CLOSE, NULL, 0);
        break;

    case AI_UI_ACT_OPEN_IMG_ATTACH_LIST:
        ai_ui_disp_msg_sync(AI_UI_DISP_ALBUM_SELECT_IMG, NULL, 0);
        break;

    case AI_UI_ACT_ADD_IMG_ATTACH: {
        ai_ui_disp_msg_sync(AI_UI_DISP_ADD_CHAT_ATTACH_IMG, data, strlen((char *)data));
        ai_picture_input_add_from_album((char *)data, NULL);
    } break;

    case AI_UI_ACT_DEL_IMG_ATTACH: {
        ai_picture_input_del_from_album((char *)data);
    } break;

#if defined(ENABLE_PRINTER) && (ENABLE_PRINTER == 1)
    case AI_UI_ACT_PRINT_IMG: {
        if (NULL == data || 0 == len) {
            PR_ERR("print: filename is null");
            break;
        }
        OPERATE_RET print_rt = app_print_img_from_album((const char *)data);
        int32_t result = (int32_t)print_rt;
        ai_ui_disp_msg(AI_UI_DISP_PRINT_RESULT, (uint8_t *)&result, sizeof(result));
    } break;
#endif /* ENABLE_PRINTER */

#endif /* ENABLE_IMAGE_ALBUM */
    default:
        break;
    }
}


void app_ui_action_register(void)
{
    ai_ui_action_cb_register(__app_ui_action_handle);
}

#endif
