/**
 * @file app_ui_action.c
 * @brief Dispatch UI actions and coordinate camera preview for Your Chat Bot.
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
#if defined(ENABLE_COMP_AI_MCP) && (ENABLE_COMP_AI_MCP == 1)
#include "ai_mcp.h"
#endif
#endif

#if defined(ENABLE_PRINTER) && (ENABLE_PRINTER == 1)
#include "app_printer.h"
#endif

/***********************************************************
************************macro define************************
***********************************************************/
#if defined(BOARD_CHOICE_NICEMCU_T5_2_8ISP) && BOARD_CHOICE_NICEMCU_T5_2_8ISP && defined(ENABLE_AI_CHAT_GUI_WECHAT) && \
    ENABLE_AI_CHAT_GUI_WECHAT && defined(ENABLE_COMP_AI_MCP) && ENABLE_COMP_AI_MCP
#define VOICE_PHOTO_COUNTDOWN_MS           5000u
#define VOICE_PHOTO_FIRST_FRAME_TIMEOUT_MS 1000u
#endif

/***********************************************************
***********************typedef define***********************
***********************************************************/
#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
typedef enum {
    CAMERA_PREVIEW_CLOSED,
    CAMERA_PREVIEW_TOUCH,
    CAMERA_PREVIEW_VOICE,
} CAMERA_PREVIEW_OWNER_E;

static CAMERA_PREVIEW_OWNER_E sg_camera_preview;
static MUTEX_HANDLE           sg_camera_lock;
static bool                   sg_photo_busy;
static bool                   sg_ai_vision_enabled = false;
#ifdef VOICE_PHOTO_COUNTDOWN_MS
static SEM_HANDLE sg_voice_preview_ready;
static bool       sg_waiting_for_voice_preview;
static SYS_TIME_T sg_voice_preview_started_at;
#endif
#endif

/***********************************************************
***********************function define**********************
***********************************************************/
#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
/**
 * @brief Send a camera preview frame and update the voice capture countdown.
 *
 * @param frame The camera frame to display.
 */
static void __display_camera_yuv_fram(TDL_CAMERA_FRAME_T *frame)
{
    AI_UI_VIDEO_T video = {0};

    if (NULL == frame) {
        return;
    }

    video.width  = frame->width;
    video.height = frame->height;
    video.yuv422 = frame->data;
    video.len    = frame->data_len;

#ifdef VOICE_PHOTO_COUNTDOWN_MS
    tal_mutex_lock(sg_camera_lock);
    const bool voice_preview = sg_voice_preview_ready && sg_camera_preview == CAMERA_PREVIEW_VOICE;
    const bool first_frame   = voice_preview && sg_waiting_for_voice_preview;
    if (voice_preview) {
        SYS_TIME_T elapsed = first_frame ? 0 : tal_system_get_millisecond() - sg_voice_preview_started_at;
        if (elapsed < VOICE_PHOTO_COUNTDOWN_MS) {
            video.countdown_s = (VOICE_PHOTO_COUNTDOWN_MS - elapsed + 999u) / 1000u;
        }
    }
    tal_mutex_unlock(sg_camera_lock);

    if (ai_ui_disp_msg_sync(AI_UI_DISP_CAMERA_FLUSH, (uint8_t *)&video, sizeof(video)) == OPRT_OK && first_frame) {
        tal_mutex_lock(sg_camera_lock);
        if (sg_waiting_for_voice_preview && sg_camera_preview == CAMERA_PREVIEW_VOICE) {
            sg_voice_preview_started_at  = tal_system_get_millisecond();
            sg_waiting_for_voice_preview = false;
            tal_semaphore_post(sg_voice_preview_ready);
        }
        tal_mutex_unlock(sg_camera_lock);
    }
#else
    ai_ui_disp_msg_sync(AI_UI_DISP_CAMERA_FLUSH, (uint8_t *)&video, sizeof(video));
#endif
}

/**
 * @brief Open the camera preview and assign an owner if the preview is closed.
 *
 * @param owner The source of the preview request.
 * @warning The caller must hold the camera lock.
 */
static void __open_camera_preview(CAMERA_PREVIEW_OWNER_E owner)
{
    if (sg_camera_preview != CAMERA_PREVIEW_CLOSED) {
        return;
    }

    OPERATE_RET rt = ai_ui_disp_msg_sync(AI_UI_DISP_CAMERA_OPEN, NULL, 0);
    if (OPRT_OK != rt) {
        PR_ERR("open camera preview failed, rt:%d", rt);
        return;
    }
    sg_camera_preview = owner;
    ai_video_set_yuv_frame_flush_cb(__display_camera_yuv_fram);
    TUYA_CALL_ERR_LOG(ai_video_start());
}

/**
 * @brief Stop the camera preview and release any wait for the first frame.
 *
 * @warning The caller must hold the camera lock.
 */
static void __close_camera_preview(void)
{
    if (sg_camera_preview == CAMERA_PREVIEW_CLOSED) {
        return;
    }

    ai_video_stop();
    ai_video_set_yuv_frame_flush_cb(NULL);
    ai_ui_disp_msg_sync(AI_UI_DISP_CAMERA_CLOSE, NULL, 0);
    sg_camera_preview = CAMERA_PREVIEW_CLOSED;
#ifdef VOICE_PHOTO_COUNTDOWN_MS
    if (sg_waiting_for_voice_preview) {
        sg_waiting_for_voice_preview = false;
        tal_semaphore_post(sg_voice_preview_ready);
    }
#endif
}

#if defined(ENABLE_COMP_AI_MCP) && (ENABLE_COMP_AI_MCP == 1)
/**
 * @brief Reserve the JPEG capture slot and wait for the voice capture delay.
 *
 * @return OPRT_OK if the slot is reserved.
 * @return OPRT_RESOURCE_NOT_READY if another capture holds the slot.
 */
static OPERATE_RET __begin_voice_photo(void)
{
    tal_mutex_lock(sg_camera_lock);
    if (sg_photo_busy) {
        tal_mutex_unlock(sg_camera_lock);
        return OPRT_RESOURCE_NOT_READY;
    }

    sg_photo_busy = true;
    __open_camera_preview(CAMERA_PREVIEW_VOICE);
#ifdef VOICE_PHOTO_COUNTDOWN_MS
    const bool countdown = sg_voice_preview_ready && sg_camera_preview == CAMERA_PREVIEW_VOICE;
    if (countdown) {
        tal_semaphore_wait(sg_voice_preview_ready, 0);
        sg_waiting_for_voice_preview = true;
    }
#endif
    tal_mutex_unlock(sg_camera_lock);

#ifdef VOICE_PHOTO_COUNTDOWN_MS
    if (countdown) {
        if (tal_semaphore_wait(sg_voice_preview_ready, VOICE_PHOTO_FIRST_FRAME_TIMEOUT_MS) != OPRT_OK) {
            /* Keep the capture bounded if the preview never produces a frame. */
            tal_mutex_lock(sg_camera_lock);
            if (sg_waiting_for_voice_preview) {
                sg_voice_preview_started_at  = tal_system_get_millisecond();
                sg_waiting_for_voice_preview = false;
            }
            tal_mutex_unlock(sg_camera_lock);
        }
        tal_system_sleep(VOICE_PHOTO_COUNTDOWN_MS);
        return OPRT_OK;
    }
#endif
    tal_system_sleep(3000);
    return OPRT_OK;
}

/**
 * @brief Close the voice-owned preview and release the JPEG capture slot.
 */
static void __end_voice_photo(void)
{
    tal_mutex_lock(sg_camera_lock);
    if (sg_camera_preview == CAMERA_PREVIEW_VOICE) {
        __close_camera_preview();
    }
    sg_photo_busy = false;
    tal_mutex_unlock(sg_camera_lock);
}
#endif
#endif /* ENABLE_COMP_AI_VIDEO */

/**
 * @brief Dispatch an action received from the UI.
 *
 * @param action The requested UI action.
 * @param data The action payload.
 * @param len The payload length in bytes.
 */
static void __app_ui_action_handle(AI_UI_ACTION_E action, uint8_t *data, uint32_t len)
{
    switch (action) {
#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
    case AI_UI_ACT_OPEN_CAMERA:
        sg_ai_vision_enabled = false;
        tal_mutex_lock(sg_camera_lock);
        __open_camera_preview(CAMERA_PREVIEW_TOUCH);
        tal_mutex_unlock(sg_camera_lock);
        break;

    case AI_UI_ACT_TAKE_PHOTO: {
        tal_mutex_lock(sg_camera_lock);
        if (sg_photo_busy || sg_camera_preview == CAMERA_PREVIEW_CLOSED) {
            tal_mutex_unlock(sg_camera_lock);
            break;
        }
        sg_photo_busy = true;
        tal_mutex_unlock(sg_camera_lock);

        uint8_t *jpeg     = NULL;
        uint32_t jpeg_len = 0;
        ai_video_get_jpeg_frame(&jpeg, &jpeg_len);

        if (jpeg && jpeg_len) {
#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
            char name[AI_PICTURE_NAME_MAX_LEN + 1] = {0};
            ai_picture_save_to_album(jpeg, jpeg_len, NULL, name);
#endif
            if (sg_ai_vision_enabled) {
                /* Close camera so the user sees the AI response in chat */
                tal_mutex_lock(sg_camera_lock);
                __close_camera_preview();
                tal_mutex_unlock(sg_camera_lock);
#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
                ai_ui_disp_msg(AI_UI_DISP_USER_IMAGE_LINK, (uint8_t *)name, strlen(name));

                ai_picture_input_recognize(jpeg, jpeg_len);
#endif
            } else {
                ai_ui_disp_msg_sync(AI_UI_DISP_CAMERA_THUMB, jpeg, jpeg_len);
            }

            ai_video_jpeg_image_free(&jpeg);
        }
        tal_mutex_lock(sg_camera_lock);
        sg_photo_busy = false;
        tal_mutex_unlock(sg_camera_lock);
    } break;

    case AI_UI_ACT_CLOSE_CAMER:
        tal_mutex_lock(sg_camera_lock);
        __close_camera_preview();
        tal_mutex_unlock(sg_camera_lock);
        break;

    case AI_UI_ACT_CAMERA_AI_ON:
        sg_ai_vision_enabled = true;
        break;

    case AI_UI_ACT_CAMERA_AI_OFF:
        sg_ai_vision_enabled = false;
        break;
#endif /* ENABLE_COMP_AI_VIDEO */

#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
    case AI_UI_ACT_OPEN_ALBUM: {
#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
        tal_mutex_lock(sg_camera_lock);
        if (sg_camera_preview == CAMERA_PREVIEW_VOICE) {
            tal_mutex_unlock(sg_camera_lock);
            break;
        }
#endif
        char *album_name = ai_picture_get_album_name();
        if (album_name) {
            ai_ui_disp_msg_sync(AI_UI_DISP_ALBUM_OPEN, (uint8_t *)album_name, strlen(album_name));
        }
#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
        tal_mutex_unlock(sg_camera_lock);
#endif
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
        uint32_t              i;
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
        int32_t     result   = (int32_t)print_rt;
        ai_ui_disp_msg(AI_UI_DISP_PRINT_RESULT, (uint8_t *)&result, sizeof(result));
    } break;
#endif /* ENABLE_PRINTER */

#endif /* ENABLE_IMAGE_ALBUM */
    default:
        break;
    }
}

/**
 * @brief Initialize camera action resources and register the app's UI callbacks.
 */
void app_ui_action_register(void)
{
#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
    OPERATE_RET rt = tal_mutex_create_init(&sg_camera_lock);
    if (OPRT_OK != rt) {
        PR_ERR("create camera lock failed, rt:%d", rt);
        return;
    }
#if defined(ENABLE_COMP_AI_MCP) && (ENABLE_COMP_AI_MCP == 1)
#ifdef VOICE_PHOTO_COUNTDOWN_MS
    TUYA_CALL_ERR_LOG(tal_semaphore_create_init(&sg_voice_preview_ready, 0, 1));
#endif
    ai_mcp_set_photo_hooks(__begin_voice_photo, __end_voice_photo);
#endif
#endif
    ai_ui_action_cb_register(__app_ui_action_handle);
}

#endif
