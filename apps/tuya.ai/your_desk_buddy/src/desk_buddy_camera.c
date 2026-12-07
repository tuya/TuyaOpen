/**
 * @file desk_buddy_camera.c
 * @brief Desk Buddy camera preview, photo capture, and AI vision bridge.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"
#include "desk_buddy_camera.h"

#ifdef ENABLE_DESK_BUDDY_CAMERA
#include "ai_picture.h"
#include "ai_video_input.h"
#include "ai_ui_camera.h"
#include "tdl_camera_frame.h"
#include <stdatomic.h>
#include <string.h>

enum { PREVIEW_WIDTH = 256, PREVIEW_HEIGHT = 192, PREVIEW_PERIOD_MS = 100,
       REPLY_TIMEOUT_MS = 20000 };

static MUTEX_HANDLE preview_lock;
static lv_image_dsc_t preview[2];
static unsigned preview_back;
static bool preview_allocation_reported;

static atomic_bool page_visible;
static atomic_bool preview_active;
static atomic_bool capture_requested;
static atomic_bool online;
static atomic_uint generation;
static atomic_uint reply_generation;
static atomic_bool reply_done;
static atomic_bool reply_has_text;
static atomic_uint connector = 4U;
static bool opened;
static unsigned opened_connector;
static unsigned applied_generation;
static uint32_t request_time;
static DESK_BUDDY_CAMERA_UI_CB_T ui_cb;

static void camera_ui_preview(const lv_image_dsc_t *image)
{
    if (ui_cb.preview != NULL) ui_cb.preview(image);
}

static void camera_ui_message(const char *text)
{
    if (ui_cb.message != NULL) ui_cb.message(text);
}

static void camera_ui_append_message(const char *text, size_t length)
{
    if (ui_cb.append_message != NULL) ui_cb.append_message(text, length);
}

static void camera_ui_photo_saved(void)
{
    if (ui_cb.photo_saved != NULL) ui_cb.photo_saved();
}

static void camera_ui_connector_changed(unsigned connector)
{
    if (ui_cb.connector_changed != NULL) ui_cb.connector_changed(connector);
}

void desk_buddy_camera_set_ui_callbacks(const DESK_BUDDY_CAMERA_UI_CB_T *callbacks)
{
    if (callbacks == NULL) {
        memset(&ui_cb, 0, sizeof(ui_cb));
    } else {
        ui_cb = *callbacks;
    }
}

/* The preview mutex protects buffer ownership. Hold it before taking the display lock. */
static void release_preview_buffers(void)
{
    for (unsigned i = 0; i < 2U; ++i) {
        tal_free((void *)preview[i].data);
        preview[i].data = NULL;
    }
    preview_back = 0U;
}

static bool allocate_preview_buffers(void)
{
    for (unsigned i = 0; i < 2U; ++i) {
        preview[i] = (lv_image_dsc_t){
            .header.magic = LV_IMAGE_HEADER_MAGIC,
            .header.cf = LV_COLOR_FORMAT_RGB565,
            .header.w = PREVIEW_WIDTH,
            .header.h = PREVIEW_HEIGHT,
            .header.stride = PREVIEW_WIDTH * sizeof(uint16_t),
            .data_size = PREVIEW_WIDTH * PREVIEW_HEIGHT * sizeof(uint16_t),
        };
        preview[i].data = tal_malloc(preview[i].data_size);
        if (preview[i].data == NULL) {
            release_preview_buffers();
            return false;
        }
    }
    return true;
}

static void preview_frame(TDL_CAMERA_FRAME_HANDLE_T frame)
{
    static uint32_t last_frame;
    unsigned session = atomic_load(&generation);
    if (!atomic_load(&preview_active)) return;

    TDL_CAMERA_FRAME_INFO_T info;
    if (tdl_camera_frame_get_info(frame, &info) != OPRT_OK ||
        info.fmt != TUYA_FRAME_FMT_YUV422 || info.width != COMP_AI_VIDEO_WIDTH ||
        info.height != COMP_AI_VIDEO_HEIGHT || info.stride < COMP_AI_VIDEO_WIDTH * 2U) return;

    if (tal_mutex_lock(preview_lock) != OPRT_OK) return;
    uint32_t now = (uint32_t)tal_system_get_millisecond();
    if (!atomic_load(&preview_active) || session != atomic_load(&generation) ||
        now - last_frame < PREVIEW_PERIOD_MS) goto unlock;

    if (preview[0].data == NULL && !allocate_preview_buffers()) {
        last_frame = now;
        if (!preview_allocation_reported) {
            PR_WARN("[CAM] preview allocation failed: two 98304-byte buffers");
            preview_allocation_reported = true;
        }
        goto unlock;
    }

    lv_image_dsc_t *back = &preview[preview_back];
    AI_UI_VIDEO_T video = {.frame = frame, .width = info.width, .height = info.height};
    if (ai_ui_camera_render_rgb565(&video, (uint16_t *)back->data, PREVIEW_WIDTH, PREVIEW_HEIGHT) == OPRT_OK) {
        if (atomic_load(&preview_active) && session == atomic_load(&generation) &&
            atomic_load(&page_visible) && ui_cb.preview != NULL) {
            camera_ui_preview(back);
            preview_back ^= 1U;
            last_frame = now;
        }
    }

unlock:
    tal_mutex_unlock(preview_lock);
}

void desk_buddy_camera_set_page_visible(bool visible)
{
    bool previous = atomic_exchange(&page_visible, visible);
    if (previous == visible) {
        return;
    }
    atomic_store(&preview_active, false);
    atomic_store(&capture_requested, false);
    atomic_store(&reply_generation, 0);
    atomic_fetch_add(&generation, 1U);
    if (visible) camera_ui_message("正在打开摄像头");
}

void desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_T action)
{
    if (action == DESK_BUDDY_CAMERA_ACTION_ROTATE) {
        atomic_store(&connector, atomic_load(&connector) == 4U ? 3U : 4U);
        camera_ui_connector_changed(atomic_load(&connector));
        camera_ui_preview(NULL);
        atomic_store(&preview_active, false);
        atomic_fetch_add(&generation, 1U);
    } else if (!atomic_load(&preview_active)) {
        if (atomic_load(&page_visible)) {
            atomic_fetch_add(&generation, 1U);
        } else {
            desk_buddy_camera_set_page_visible(true);
        }
    } else if (atomic_load(&reply_generation) == 0U) {
        atomic_store(&capture_requested, true);
    }
}

OPERATE_RET desk_buddy_camera_init(void)
{
    OPERATE_RET rt;
    TUYA_CALL_ERR_RETURN(tal_mutex_create_init(&preview_lock));
    rt = ai_video_set_yuv_frame_flush_cb(preview_frame);
    if (rt != OPRT_OK) {
        tal_mutex_release(preview_lock);
        preview_lock = NULL;
        return rt;
    }
    return OPRT_OK;
}

static void close_camera(void)
{
    atomic_store(&preview_active, false);
    if (opened) {
        OPERATE_RET rt = ai_video_deinit();
        if (rt != OPRT_OK) PR_WARN("[CAM] close failed: %d", rt);
        opened = false;
        opened_connector = 0U;
    }
    if (preview_lock != NULL && tal_mutex_lock(preview_lock) == OPRT_OK) {
        if (preview[0].data != NULL) {
            camera_ui_preview(NULL);
            release_preview_buffers();
        }
        preview_allocation_reported = false;
        tal_mutex_unlock(preview_lock);
    }
}

static void pause_camera(void)
{
    atomic_store(&preview_active, false);
    if (opened) {
        OPERATE_RET rt = ai_video_stop();
        if (rt != OPRT_OK) {
            PR_WARN("[CAM] stop failed: %d", rt);
        }
    }
    if (preview_lock != NULL && tal_mutex_lock(preview_lock) == OPRT_OK) {
        if (preview[0].data != NULL) {
            camera_ui_preview(NULL);
            release_preview_buffers();
        }
        preview_allocation_reported = false;
        tal_mutex_unlock(preview_lock);
    }
}

static void message(unsigned session, const char *text)
{
    if (atomic_load(&page_visible) && session == atomic_load(&generation)) {
        camera_ui_message(text);
    }
}

void desk_buddy_camera_poll(void)
{
    unsigned session = atomic_load(&generation);
    if (session != applied_generation) {
        applied_generation = session;
        if (atomic_load(&page_visible)) {
            const char *camera = atomic_load(&connector) == 4U ? CAMERA_NAME_2 : CAMERA_NAME;
            OPERATE_RET rt = OPRT_OK;

            if (opened && opened_connector != atomic_load(&connector)) {
                close_camera();
            }
            if (!opened) {
                rt = ai_video_set_device(camera);
                if (rt == OPRT_OK) rt = ai_video_init();
                opened = rt == OPRT_OK;
                opened_connector = opened ? atomic_load(&connector) : 0U;
            }
            if (opened) rt = ai_video_start();
            if (rt != OPRT_OK) {
                close_camera();
                message(session, "摄像头打开失败");
            } else if (atomic_load(&generation) == session) {
                atomic_store(&preview_active, true);
                message(session, "");
            }
        } else {
            pause_camera();
        }
    }

    unsigned pending = atomic_load(&reply_generation);
    if (pending != 0U) {
        bool done = atomic_exchange(&reply_done, false);
        if (done || (uint32_t)tal_system_get_millisecond() - request_time >= REPLY_TIMEOUT_MS) {
            atomic_store(&reply_generation, 0);
            if (!done) message(session, "识图超时");
        }
    }

    if (!atomic_exchange(&capture_requested, false) || !atomic_load(&preview_active) ||
        session != atomic_load(&generation)) return;

    message(session, "正在拍照");
    AI_VIDEO_IMAGE_T image;
    OPERATE_RET rt = ai_video_get_jpeg_frame(&image);
    if (rt != OPRT_OK) {
        message(session, "拍照失败");
        return;
    }
    rt = ai_picture_save_to_album(image.data, image.len, NULL, NULL);
    if (rt != OPRT_OK) PR_WARN("[CAM] album save failed: %d", rt);
    else camera_ui_photo_saved();
    message(session, rt == OPRT_OK ? "已保存" : "保存失败");
    ai_video_photo_release(&image);
}

void desk_buddy_camera_set_online(bool connected)
{
    atomic_store(&online, connected);
}

void desk_buddy_camera_chat_event(const AI_NOTIFY_EVENT_T *event)
{
    unsigned session = atomic_load(&reply_generation);
    if (session == 0U || !atomic_load(&page_visible)) return;
    if (event->type != AI_USER_EVT_TEXT_STREAM_START && event->type != AI_USER_EVT_TEXT_STREAM_DATA &&
        event->type != AI_USER_EVT_TEXT_STREAM_STOP && event->type != AI_USER_EVT_TEXT_STREAM_ABORT) return;

    const AI_NOTIFY_TEXT_T *text = event->data;
    if (atomic_load(&reply_generation) == session && atomic_load(&generation) == session) {
        if (event->type != AI_USER_EVT_TEXT_STREAM_ABORT && text && text->data && text->datalen) {
            if (!atomic_load(&reply_has_text)) camera_ui_message("");
            camera_ui_append_message(text->data, text->datalen);
            atomic_store(&reply_has_text, true);
        }
        if (event->type == AI_USER_EVT_TEXT_STREAM_ABORT || event->type == AI_USER_EVT_TEXT_STREAM_STOP) {
            if (event->type == AI_USER_EVT_TEXT_STREAM_ABORT) camera_ui_message("识图中断");
            else if (!atomic_load(&reply_has_text)) camera_ui_message("未收到识图结果");
            atomic_store(&reply_done, true);
        }
    }
}
#endif
