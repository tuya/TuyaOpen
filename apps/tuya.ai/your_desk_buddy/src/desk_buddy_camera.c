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
#include "tkl_memory.h"
#if defined(ENABLE_DMA2D) && ENABLE_DMA2D
#include "tal_dma2d.h"
#define PREVIEW_ADDR_ALIGN DMA2D_DST_ADDR_ALIGN
#define PREVIEW_STRIDE_ALIGN DMA2D_DST_STRIDE_ALIGN
#else
#define PREVIEW_ADDR_ALIGN 1U
#define PREVIEW_STRIDE_ALIGN 1U
#endif
#include <stdatomic.h>
#include <string.h>

/* The preview shows the center of the sensor at native pixel density. */
enum { PREVIEW_WIDTH = 248, PREVIEW_HEIGHT = DESK_BUDDY_PREVIEW_HEIGHT, PREVIEW_PERIOD_MS = 100,
       FIRST_FRAME_TIMEOUT_MS = 2000, PREVIEW_STALL_TIMEOUT_MS = 1500,
       PREVIEW_STABLE_MS = 5000, OPEN_ATTEMPTS = 2, REPLY_TIMEOUT_MS = 20000 };

static MUTEX_HANDLE preview_lock;
static void *preview_alloc[2];
static uint32_t preview_stride;
static uint16_t *preview[2];       /* PSRAM slots owned by the camera producer. */
static lv_image_dsc_t display;     /* Only this SRAM image is exposed to LVGL. */
static bool preview_rotate_cw; /* Fixed for the lifetime of the preview buffers. */
static int preview_latest = -1;
static int preview_inflight = -1;
static uint32_t preview_last_frame;
static bool preview_allocation_reported;

static atomic_bool page_visible;
/* Zero means no stream / no pending shutter. */
static atomic_uint stream_session;
static atomic_uint capture_requested;
static atomic_uint retry_session;
static atomic_bool online;
static atomic_uint generation;
static atomic_uint reply_generation;
static atomic_bool reply_done;
static atomic_bool reply_has_text;
static atomic_uint connector = 4U;
static bool opened;
static bool streaming;
static unsigned opened_connector;
static unsigned applied_generation;
static uint32_t request_time;
/* The I/O task owns the watchdog. Count only frames delivered to the UI. */
static unsigned open_attempts;
static bool has_frame;
static uint32_t first_frame_at;
static uint32_t last_progress_at;
static DESK_BUDDY_CAMERA_UI_CB_T ui_cb;

bool desk_buddy_camera_session_current(unsigned session)
{
    return session != 0U && session == atomic_load(&generation) && atomic_load(&page_visible);
}

static void message(unsigned session, const char *text)
{
    if (ui_cb.message && desk_buddy_camera_session_current(session)) ui_cb.message(session, text);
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

/* preview_lock owns preview buffer lifetime only. It must never be held while
 * calling into LVGL, and LVGL callbacks must never acquire it. */
static void release_preview_buffers_locked(void)
{
    for (unsigned i = 0; i < 2U; ++i) {
        if (preview_alloc[i]) tkl_system_psram_free(preview_alloc[i]);
        preview_alloc[i] = NULL;
        preview[i] = NULL;
    }
    tal_free((void *)display.data);
    display = (lv_image_dsc_t){0};
    preview_latest = -1;
    preview_inflight = -1;
    preview_last_frame = 0U;
}

static bool allocate_preview_buffers_locked(void)
{
    preview_rotate_cw = opened_connector == 4U;
    const unsigned width = preview_rotate_cw ? COMP_AI_VIDEO_HEIGHT : PREVIEW_WIDTH;
    display = (lv_image_dsc_t){
        .header.magic = LV_IMAGE_HEADER_MAGIC,
        .header.cf = LV_COLOR_FORMAT_RGB565,
        .header.w = width,
        .header.h = PREVIEW_HEIGHT,
        .header.stride = width * sizeof(uint16_t),
        .data_size = width * PREVIEW_HEIGHT * sizeof(uint16_t),
    };
    display.data = tal_malloc(display.data_size);
    if (!display.data) return false;
    const uint32_t crop_width = preview_rotate_cw ? PREVIEW_HEIGHT : width;
    const uint32_t crop_height = preview_rotate_cw ? width : PREVIEW_HEIGHT;
    preview_stride = (crop_width * 2U + PREVIEW_STRIDE_ALIGN - 1U) & ~(PREVIEW_STRIDE_ALIGN - 1U);
    for (unsigned i = 0; i < 2U; ++i) {
        preview_alloc[i] = tkl_system_psram_malloc(preview_stride * crop_height + PREVIEW_ADDR_ALIGN - 1U);
        if (!preview_alloc[i]) {
            release_preview_buffers_locked();
            return false;
        }
        preview[i] = (uint16_t *)(((uintptr_t)preview_alloc[i] + PREVIEW_ADDR_ALIGN - 1U) &
                                   ~(uintptr_t)(PREVIEW_ADDR_ALIGN - 1U));
    }
    return true;
}

static bool prepare_preview_buffers(void)
{
    if (preview_lock == NULL || tal_mutex_lock(preview_lock) != OPRT_OK) return false;
    bool ready = display.data != NULL || allocate_preview_buffers_locked();
    tal_mutex_unlock(preview_lock);
    if (ready) {
        preview_allocation_reported = false;
    } else if (!preview_allocation_reported) {
        PR_WARN("[CAM] preview allocation failed for SRAM display or PSRAM slots");
        preview_allocation_reported = true;
    }
    return ready;
}

static void clear_preview_display(void)
{
    /* Detach LVGL before freeing data. No preview_lock is held here. */
    if (ui_cb.preview) ui_cb.preview(0U, NULL, NULL, 0U, false);
    if (preview_lock != NULL && tal_mutex_lock(preview_lock) == OPRT_OK) {
        release_preview_buffers_locked();
        tal_mutex_unlock(preview_lock);
    }
}

static void publish_preview(unsigned session)
{
    if (!ui_cb.preview || !desk_buddy_camera_session_current(session)) return;

    int index;
    if (preview_lock == NULL || tal_mutex_lock(preview_lock) != OPRT_OK) return;
    index = preview_latest;
    if (index < 0) {
        tal_mutex_unlock(preview_lock);
        return;
    }
    preview_latest = -1;
    preview_inflight = index;
    tal_mutex_unlock(preview_lock);

    /* The producer can fill the other slot while the UI acquires its lock. */
    bool published = ui_cb.preview(session, &display, preview[index], preview_stride, preview_rotate_cw);
    if (tal_mutex_lock(preview_lock) != OPRT_OK) return;
    preview_inflight = -1;
    tal_mutex_unlock(preview_lock);
    if (!published || !desk_buddy_camera_session_current(session)) return;

    last_progress_at = (uint32_t)tal_system_get_millisecond();
    if (!has_frame) {
        first_frame_at = last_progress_at;
        has_frame = true;
        message(session, "");
    } else if (last_progress_at - first_frame_at >= PREVIEW_STABLE_MS) {
        open_attempts = 1U;
    }
}

static void preview_frame(TDL_CAMERA_FRAME_HANDLE_T frame)
{
    unsigned session = atomic_load(&stream_session);
    if (!desk_buddy_camera_session_current(session)) return;

    TDL_CAMERA_FRAME_INFO_T info;
    if (tdl_camera_frame_get_info(frame, &info) != OPRT_OK ||
        info.fmt != TUYA_FRAME_FMT_YUV422 || info.width != COMP_AI_VIDEO_WIDTH ||
        info.height != COMP_AI_VIDEO_HEIGHT || info.stride < COMP_AI_VIDEO_WIDTH * 2U) return;

    if (preview_lock == NULL || tal_mutex_lock(preview_lock) != OPRT_OK) return;
    uint32_t now = (uint32_t)tal_system_get_millisecond();
    if (session != atomic_load(&stream_session) || !desk_buddy_camera_session_current(session) ||
        now - preview_last_frame < PREVIEW_PERIOD_MS || display.data == NULL) goto unlock;

    /* Do not overwrite a pending frame if rendering the next one fails. */
    int write_index = (preview_latest == 0 || preview_inflight == 0) ? 1 : 0;
    if (write_index == preview_latest || write_index == preview_inflight) goto unlock;

    AI_UI_VIDEO_T video = {.frame = frame, .width = info.width, .height = info.height};
    uint16_t crop_w = preview_rotate_cw ? display.header.h : display.header.w;
    uint16_t crop_h = preview_rotate_cw ? display.header.w : display.header.h;
    if (ai_ui_camera_crop_rgb565_stride(&video, preview[write_index], crop_w, crop_h, preview_stride) == OPRT_OK) {
        preview_latest = write_index;
        preview_last_frame = now;
    }

unlock:
    tal_mutex_unlock(preview_lock);
}

static void change_session(void)
{
    atomic_store(&stream_session, 0U);
    atomic_store(&capture_requested, 0U);
    atomic_store(&reply_generation, 0U);
    atomic_store(&retry_session, 0U);
    atomic_fetch_add(&generation, 1U);
}

void desk_buddy_camera_set_page_visible(bool visible)
{
    if (atomic_exchange(&page_visible, visible) != visible) change_session();
}

void desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_T action)
{
    if (!atomic_load(&page_visible)) return;
    if (action == DESK_BUDDY_CAMERA_ACTION_ROTATE) {
        atomic_store(&connector, atomic_load(&connector) == 4U ? 3U : 4U);
        change_session();
        return;
    }
    unsigned session = atomic_load(&stream_session);
    if (session == 0U) {
        /* Ignore clicks while opening. A terminal error enables manual retry. */
        if (desk_buddy_camera_session_current(atomic_load(&retry_session))) change_session();
    } else if (desk_buddy_camera_session_current(session) && atomic_load(&reply_generation) == 0U) {
        atomic_store(&capture_requested, session);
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
    atomic_store(&stream_session, 0U);
    atomic_store(&capture_requested, 0U);
    if (opened) {
        OPERATE_RET rt = ai_video_deinit();
        if (rt != OPRT_OK) PR_WARN("[CAM] close failed: %d", rt);
        opened = false;
        streaming = false;
        opened_connector = 0U;
    }
    clear_preview_display();
}

static void pause_camera(void)
{
    atomic_store(&stream_session, 0U);
    atomic_store(&capture_requested, 0U);
    if (opened) {
        OPERATE_RET rt = ai_video_stop();
        if (rt != OPRT_OK) {
            PR_WARN("[CAM] stop failed: %d", rt);
            close_camera();
            return;
        }
        streaming = false;
    }
    clear_preview_display();
}

static void preview_failed(unsigned session, const char *reason)
{
    close_camera();
    if (!desk_buddy_camera_session_current(session)) return;
    if (open_attempts < OPEN_ATTEMPTS) {
        message(session, "正在打开摄像头");
        return;
    }
    atomic_store(&retry_session, session);
    message(session, reason);
}

static void open_preview(unsigned session)
{
    unsigned target = atomic_load(&connector);
    const char *camera = target == 4U ? CAMERA_NAME_2 : CAMERA_NAME;
    ++open_attempts;
    PR_NOTICE("[CAM] opening CN%u, attempt %u", target, open_attempts);
    message(session, "正在打开摄像头");
    if (!desk_buddy_camera_session_current(session)) return;

    OPERATE_RET rt = OPRT_OK;
    if (!opened) {
        rt = ai_video_set_device(camera);
        if (rt == OPRT_OK) rt = ai_video_init();
        opened = rt == OPRT_OK;
        opened_connector = opened ? target : 0U;
    }
    if (!desk_buddy_camera_session_current(session)) return;
    if (opened && !prepare_preview_buffers()) {
        open_attempts = OPEN_ATTEMPTS;
        preview_failed(session, "预览内存不足");
        return;
    }
    if (!desk_buddy_camera_session_current(session)) return;
    if (opened) rt = ai_video_start();
    if (rt != OPRT_OK) {
        PR_WARN("[CAM] CN%u open failed: %d, attempt %u", target, rt, open_attempts);
        preview_failed(session, "摄像头打开失败");
        return;
    }
    atomic_store(&capture_requested, 0U);
    streaming = true;
    has_frame = false;
    last_progress_at = (uint32_t)tal_system_get_millisecond();
    if (desk_buddy_camera_session_current(session)) atomic_store(&stream_session, session);
}

void desk_buddy_camera_poll(void)
{
    unsigned session = atomic_load(&generation);
    if (session != applied_generation) {
        applied_generation = session;
        open_attempts = 0U;
        if (!atomic_load(&page_visible)) {
            pause_camera();
            return;
        }
        unsigned target = atomic_load(&connector);
        /* Even a rapid CN4 -> CN3 -> CN4 must discard the previous frame. */
        if (opened && opened_connector != target) close_camera();
        else if (streaming) pause_camera();
        if (!desk_buddy_camera_session_current(session)) return;
        camera_ui_connector_changed(target);
    }
    if (!desk_buddy_camera_session_current(session)) return;
    if (!streaming) {
        if (open_attempts < OPEN_ATTEMPTS) open_preview(session);
        return;
    }

    publish_preview(session);
    if (!desk_buddy_camera_session_current(session)) return;
    uint32_t now = (uint32_t)tal_system_get_millisecond();
    uint32_t timeout = has_frame ? PREVIEW_STALL_TIMEOUT_MS : FIRST_FRAME_TIMEOUT_MS;
    if (now - last_progress_at >= timeout) {
        PR_WARN("[CAM] CN%u %s, attempt %u", opened_connector,
                has_frame ? "preview stalled" : "first frame timeout", open_attempts);
        preview_failed(session, "摄像头无画面");
        return;
    }
    if (!has_frame) return;

    unsigned pending = atomic_load(&reply_generation);
    if (pending != 0U) {
        bool done = atomic_exchange(&reply_done, false);
        if (done || (uint32_t)tal_system_get_millisecond() - request_time >= REPLY_TIMEOUT_MS) {
            atomic_store(&reply_generation, 0);
            if (!done) message(session, "识图超时");
        }
    }

    if (atomic_exchange(&capture_requested, 0U) != session || !desk_buddy_camera_session_current(session)) return;

    message(session, "正在拍照");
    if (!desk_buddy_camera_session_current(session)) return;
    AI_VIDEO_IMAGE_T image;
    TDL_CAMERA_PHOTO_TRANSFORM_E transform = preview_rotate_cw ? TDL_CAMERA_PHOTO_ROTATE_90_CW
                                                              : TDL_CAMERA_PHOTO_MIRROR_X;
    OPERATE_RET rt = ai_video_get_jpeg_frame_ex(&image, transform);
    if (rt != OPRT_OK) {
        message(session, "拍照失败");
        return;
    }
    if (!desk_buddy_camera_session_current(session)) {
        ai_video_photo_release(&image);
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
            if (!atomic_load(&reply_has_text)) message(session, "");
            if (ui_cb.append_message) ui_cb.append_message(session, text->data, text->datalen);
            atomic_store(&reply_has_text, true);
        }
        if (event->type == AI_USER_EVT_TEXT_STREAM_ABORT || event->type == AI_USER_EVT_TEXT_STREAM_STOP) {
            if (event->type == AI_USER_EVT_TEXT_STREAM_ABORT) message(session, "识图中断");
            else if (!atomic_load(&reply_has_text)) message(session, "未收到识图结果");
            atomic_store(&reply_done, true);
        }
    }
}
#endif
