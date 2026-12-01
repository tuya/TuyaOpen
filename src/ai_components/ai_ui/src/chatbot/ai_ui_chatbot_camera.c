/**
 * @file ai_ui_chatbot_camera.c
 * @brief Round-screen camera entry and preview overlay for the Chatbot UI.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#include "tal_api.h"

#if defined(ENABLE_AI_CHAT_GUI_CHATBOT) && (ENABLE_AI_CHAT_GUI_CHATBOT == 1) && defined(ENABLE_COMP_AI_VIDEO) &&       \
    (ENABLE_COMP_AI_VIDEO == 1)

#include "ai_ui_chatbot_camera.h"
#include "ai_ui_camera.h"
#include "ai_ui_page.h"
#include "ai_ui_icon_font.h"
#include "font_awesome_symbols.h"
#include "lv_vendor.h"
#include <stdio.h>
#include <string.h>

#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1) && \
    defined(ENABLE_IMAGE_ALBUM) && (ENABLE_IMAGE_ALBUM == 1)
#define CHATBOT_ALBUM_ENABLED 1
#include "ai_picture.h"
#include "image_album.h"
#include "image_album_scan.h"
#include "tal_image.h"
#else
#define CHATBOT_ALBUM_ENABLED 0
#endif

#if CHATBOT_ALBUM_ENABLED && defined(ENABLE_COMP_AI_VIDEO_PHOTO) && (ENABLE_COMP_AI_VIDEO_PHOTO == 1)
#define CHATBOT_CAMERA_PHOTO_ENABLED 1
#else
#define CHATBOT_CAMERA_PHOTO_ENABLED 0
#endif

#if CHATBOT_ALBUM_ENABLED
#ifndef COMP_AI_PICTURE_ALBUM_MAX_IMAGE_CNT
#define COMP_AI_PICTURE_ALBUM_MAX_IMAGE_CNT 10
#endif
#endif

LV_IMG_DECLARE(icon_camera_app);
LV_IMG_DECLARE(icon_ai_camera_on);
LV_IMG_DECLARE(icon_ai_camera_off);
#if CHATBOT_ALBUM_ENABLED
LV_IMG_DECLARE(icon_photo_app);
#endif

#define PREVIEW_MAX_WIDTH             AI_UI_CAMERA_PREVIEW_MAX_WIDTH
#define CAMERA_BUTTON_SIZE            48
#define CAMERA_ENTRY_GAP              16
#define CAMERA_ENTRY_X_OFFSET         ((CAMERA_BUTTON_SIZE + CAMERA_ENTRY_GAP) / 2)
#define CAMERA_BUTTON_BOTTOM_MARGIN   AI_UI_CAMERA_BUTTON_BOTTOM_MARGIN
#define CAMERA_PAGE_BUTTON_SIZE       42
#define CAMERA_SHUTTER_SIZE           64
#define CAMERA_THUMB_BUTTON_SIZE      52
#define CAMERA_CONTROL_BOTTOM_MARGIN  40
#define CAMERA_TITLE_TOP_OFFSET       20

static struct {
    lv_obj_t *entry;
    lv_obj_t *page;
    lv_obj_t *canvas;
    uint8_t  *front;
    uint8_t  *back;
    uint16_t  width;
    uint16_t  height;
    bool      active;
    bool      suspended;
    bool      error_reported;
    MUTEX_HANDLE lock;
    lv_obj_t *page_thumb_btn;
    lv_obj_t *page_thumb_canvas;
    lv_obj_t *page_thumb_icon;
    lv_obj_t *save_toast;
    lv_timer_t *save_toast_timer;
    lv_obj_t *ai_btn;
    lv_obj_t *ai_icon;
    bool      ai_on;
} sg_chatbot_camera;
static uint32_t sg_empty_canvas;

static void __camera_ai_apply(bool on);

static void __camera_entry_clicked(lv_event_t *event)
{
    (void)event;
    ai_ui_notify_action(AI_UI_ACT_OPEN_CAMERA, NULL, 0);
}

static void __camera_close_clicked(lv_event_t *event)
{
    (void)event;
    ai_ui_notify_action(AI_UI_ACT_CLOSE_CAMER, NULL, 0);
}

#if CHATBOT_CAMERA_PHOTO_ENABLED
static void __camera_shutter_clicked(lv_event_t *event)
{
    (void)event;
    ai_ui_notify_action(AI_UI_ACT_TAKE_PHOTO, NULL, 0);
}

static void __camera_ai_clicked(lv_event_t *event)
{
    (void)event;
    bool on = !sg_chatbot_camera.ai_on;
    __camera_ai_apply(on);
    ai_ui_notify_action(on ? AI_UI_ACT_CAMERA_AI_ON : AI_UI_ACT_CAMERA_AI_OFF, NULL, 0);
}
#endif

#if defined(ENABLE_CAMERA_2) && (ENABLE_CAMERA_2 == 1)
static void __camera_switch_clicked(lv_event_t *event)
{
    (void)event;
    ai_ui_notify_action(AI_UI_ACT_SWITCH_CAMERA, NULL, 0);
}
#endif

/* Apply AI-vision toggle styling. Caller must hold the LVGL display lock. */
static void __camera_ai_apply(bool on)
{
    sg_chatbot_camera.ai_on = on;
    if (sg_chatbot_camera.ai_btn == NULL || sg_chatbot_camera.ai_icon == NULL) {
        return;
    }
    lv_img_set_src(sg_chatbot_camera.ai_icon, on ? &icon_ai_camera_on : &icon_ai_camera_off);
}

static void __camera_open(void)
{
    lv_vendor_disp_lock();
    sg_chatbot_camera.active         = true;
    sg_chatbot_camera.error_reported = false;
    lv_obj_add_flag(sg_chatbot_camera.entry, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(sg_chatbot_camera.page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(sg_chatbot_camera.page);
    __camera_ai_apply(false);
    lv_vendor_disp_unlock();
    lv_vendor_wake();
    PR_NOTICE("Chatbot camera preview opened");
}

static void __camera_flush(AI_UI_VIDEO_T *video)
{
    if (sg_chatbot_camera.lock == NULL) {
        return;
    }

    tal_mutex_lock(sg_chatbot_camera.lock);
    if (!sg_chatbot_camera.active || video == NULL || video->frame == NULL || video->width == 0U ||
        video->height == 0U) {
        tal_mutex_unlock(sg_chatbot_camera.lock);
        return;
    }
    uint16_t width  = video->width;
    uint16_t height = video->height;
    if (width > PREVIEW_MAX_WIDTH) {
        height = (uint32_t)height * PREVIEW_MAX_WIDTH / width;
        width  = PREVIEW_MAX_WIDTH;
    }
    if (height == 0U ||
        (sg_chatbot_camera.front != NULL && (sg_chatbot_camera.width != width || sg_chatbot_camera.height != height))) {
        tal_mutex_unlock(sg_chatbot_camera.lock);
        return;
    }
    if (sg_chatbot_camera.front == NULL) {
        uint32_t size           = (uint32_t)width * height * 2U;
        sg_chatbot_camera.front = tal_malloc(size);
        sg_chatbot_camera.back  = tal_malloc(size);
        if (sg_chatbot_camera.front == NULL || sg_chatbot_camera.back == NULL) {
            tal_free(sg_chatbot_camera.front);
            tal_free(sg_chatbot_camera.back);
            sg_chatbot_camera.front = NULL;
            sg_chatbot_camera.back  = NULL;
            if (!sg_chatbot_camera.error_reported) {
                PR_WARN("Chatbot preview SRAM allocation failed: %u bytes per buffer", size);
                sg_chatbot_camera.error_reported = true;
            }
            tal_mutex_unlock(sg_chatbot_camera.lock);
            return;
        }
        sg_chatbot_camera.width  = width;
        sg_chatbot_camera.height = height;
    }
    OPERATE_RET rt = ai_ui_camera_render_rgb565(video, (uint16_t *)sg_chatbot_camera.back, width, height);
    if (rt != OPRT_OK) {
        if (!sg_chatbot_camera.error_reported) {
            PR_WARN("Chatbot preview render failed: %d", rt);
            sg_chatbot_camera.error_reported = true;
        }
        tal_mutex_unlock(sg_chatbot_camera.lock);
        return;
    }
    lv_vendor_disp_lock();
    uint8_t *previous       = sg_chatbot_camera.front;
    sg_chatbot_camera.front = sg_chatbot_camera.back;
    sg_chatbot_camera.back  = previous;
    lv_canvas_set_buffer(sg_chatbot_camera.canvas, sg_chatbot_camera.front, width, height, LV_COLOR_FORMAT_RGB565);
    lv_obj_center(sg_chatbot_camera.canvas);
    lv_vendor_disp_unlock();
    /* Event-driven input no longer provides a periodic wake for the render task. */
    lv_vendor_wake();
    tal_mutex_unlock(sg_chatbot_camera.lock);
}

static void __camera_release_buffers_locked(void)
{
    tal_free(sg_chatbot_camera.front);
    tal_free(sg_chatbot_camera.back);
    sg_chatbot_camera.front  = NULL;
    sg_chatbot_camera.back   = NULL;
    sg_chatbot_camera.width  = 0U;
    sg_chatbot_camera.height = 0U;
}

static void __camera_close(void)
{
    if (sg_chatbot_camera.lock != NULL) {
        tal_mutex_lock(sg_chatbot_camera.lock);
    }
    lv_vendor_disp_lock();
    sg_chatbot_camera.active    = false;
    sg_chatbot_camera.suspended = false;
    lv_obj_add_flag(sg_chatbot_camera.page, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_buffer(sg_chatbot_camera.canvas, &sg_empty_canvas, 2, 1, LV_COLOR_FORMAT_RGB565);
    lv_obj_clear_flag(sg_chatbot_camera.entry, LV_OBJ_FLAG_HIDDEN);
    lv_vendor_disp_unlock();
    __camera_release_buffers_locked();
    if (sg_chatbot_camera.lock != NULL) {
        tal_mutex_unlock(sg_chatbot_camera.lock);
    }
    lv_vendor_wake();
    PR_NOTICE("Chatbot camera preview closed");
}

static void __camera_suspend(void)
{
    if (!sg_chatbot_camera.active) {
        return;
    }

    if (sg_chatbot_camera.lock != NULL) {
        tal_mutex_lock(sg_chatbot_camera.lock);
    }
    lv_vendor_disp_lock();
    sg_chatbot_camera.active = false;
    lv_obj_add_flag(sg_chatbot_camera.page, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_buffer(sg_chatbot_camera.canvas, &sg_empty_canvas, 2, 1, LV_COLOR_FORMAT_RGB565);
    lv_vendor_disp_unlock();
    __camera_release_buffers_locked();
    sg_chatbot_camera.suspended = true;
    if (sg_chatbot_camera.lock != NULL) {
        tal_mutex_unlock(sg_chatbot_camera.lock);
    }

    lv_vendor_wake();
    PR_NOTICE("Chatbot camera preview suspended");
}

static void __camera_resume(void)
{
    if (!sg_chatbot_camera.suspended) {
        return;
    }

    if (sg_chatbot_camera.lock != NULL) {
        tal_mutex_lock(sg_chatbot_camera.lock);
    }
    sg_chatbot_camera.suspended = false;
    lv_vendor_disp_lock();
    sg_chatbot_camera.active         = true;
    sg_chatbot_camera.error_reported = false;
    lv_obj_add_flag(sg_chatbot_camera.entry, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(sg_chatbot_camera.page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(sg_chatbot_camera.page);
    lv_vendor_disp_unlock();
    if (sg_chatbot_camera.lock != NULL) {
        tal_mutex_unlock(sg_chatbot_camera.lock);
    }

    lv_vendor_wake();
    PR_NOTICE("Chatbot camera preview resumed");
}

static lv_obj_t *__round_button_style(lv_obj_t *parent, lv_align_t align, lv_coord_t x_ofs, lv_coord_t y_ofs,
                                      lv_coord_t size, lv_color_t bg, lv_opa_t bg_opa, lv_color_t border)
{
    lv_obj_t *button = lv_obj_create(parent);
    lv_obj_set_size(button, size, size);
    lv_obj_align(button, align, x_ofs, y_ofs);
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_set_style_bg_color(button, bg, 0);
    lv_obj_set_style_bg_opa(button, bg_opa, 0);
    lv_obj_set_style_border_color(button, border, 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(button, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(button, 6);
    return button;
}

static lv_obj_t *__round_button(lv_obj_t *parent, lv_align_t align, lv_coord_t x_ofs, lv_coord_t y_ofs)
{
    return __round_button_style(parent, align, x_ofs, y_ofs, CAMERA_BUTTON_SIZE, lv_color_white(), LV_OPA_COVER,
                                lv_color_hex(0x808080));
}

static lv_obj_t *__overlay_button(lv_obj_t *parent, lv_align_t align, lv_coord_t x_ofs, lv_coord_t y_ofs,
                                  lv_coord_t size)
{
    return __round_button_style(parent, align, x_ofs, y_ofs, size, lv_color_black(), LV_OPA_70, lv_color_white());
}

static lv_obj_t *__square_button(lv_obj_t *parent, lv_align_t align, lv_coord_t x_ofs, lv_coord_t y_ofs,
                                 lv_coord_t size)
{
    lv_obj_t *button = __overlay_button(parent, align, x_ofs, y_ofs, size);
    lv_obj_set_style_radius(button, 8, 0);
    lv_obj_set_style_border_color(button, lv_color_white(), 0);
    lv_obj_set_style_border_width(button, 2, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x333333), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_clip_corner(button, true, 0);
    return button;
}
static lv_obj_t *__icon_label(lv_obj_t *parent, const char *symbol, lv_color_t color)
{
    lv_obj_t *icon = lv_label_create(parent);
    lv_obj_set_style_text_font(icon, ai_ui_get_icon_font(), 0);
    lv_obj_set_style_text_color(icon, color, 0);
    lv_label_set_text(icon, symbol);
    lv_obj_center(icon);
    return icon;
}

#if CHATBOT_ALBUM_ENABLED
#define ALBUM_THUMB_SIZE        40
#define ALBUM_PREVIEW_SIZE      240
#define ALBUM_MAX_ITEMS         COMP_AI_PICTURE_ALBUM_MAX_IMAGE_CNT
#define ALBUM_CONTROL_SIZE      40
#define ALBUM_HEADER_TOP        20

typedef struct {
    char     name[ALBUM_FILENAME_MAX_LEN + 1];
    uint16_t width;
    uint16_t height;
} ALBUM_ITEM_T;

static struct {
    lv_obj_t             *entry;
    lv_obj_t             *thumb_icon;
    lv_obj_t             *page;
    lv_obj_t             *canvas;
    lv_obj_t             *counter;
    lv_obj_t             *empty_icon;
    lv_obj_t             *empty_text;
    lv_obj_t             *prev;
    lv_obj_t             *next;
    TAL_IMAGE_SCALE_OUT_T thumb;
    TAL_IMAGE_SCALE_OUT_T preview;
    ALBUM_ITEM_T          items[ALBUM_MAX_ITEMS];
    uint32_t              count;
    uint32_t              index;
} sg_chatbot_album;

static void __album_scan(void)
{
    IMAGE_ALBUM_SCAN_HANDLE scan = NULL;
    char                   *album = ai_picture_get_album_name();

    sg_chatbot_album.count = 0;
    if (album == NULL ||
        image_album_scan_init(album, IMAGE_ALBUM_STORAGE_TP_MEMORY, &scan) != OPRT_OK) {
        return;
    }

    IMAGE_ALBUM_SORT_OPT_T sort = {.key = IMAGE_ALBUM_SORT_SAVE_SEQ, .order = IMAGE_ALBUM_SORT_DESC};
    image_album_scan_set_sort(scan, &sort);

    ALBUM_IMAGE_ITEM_T item;
    while (sg_chatbot_album.count < ALBUM_MAX_ITEMS &&
           image_album_scan_next(scan, &item) == OPRT_OK) {
        ALBUM_ITEM_T *dst = &sg_chatbot_album.items[sg_chatbot_album.count];
        strncpy(dst->name, item.filename, ALBUM_FILENAME_MAX_LEN);
        dst->name[ALBUM_FILENAME_MAX_LEN] = '\0';
        dst->width                        = item.attr.width;
        dst->height                       = item.attr.height;
        ++sg_chatbot_album.count;
    }

    image_album_scan_deinit(scan);
}

static bool __album_decode(const char *name, uint16_t max_size, TAL_IMAGE_SCALE_OUT_T *out)
{
    IMAGE_ALBUM_HANDLE album = image_album_find_by_name(ai_picture_get_album_name());
    uint8_t           *data  = NULL;
    size_t             size  = 0;
    uint16_t           width = 0;
    uint16_t           height = 0;

    if (album == NULL || name == NULL || name[0] == '\0') {
        return false;
    }
    if (image_album_read(album, name, IMAGE_ALBUM_STORAGE_TP_MEMORY, &data, &size) != OPRT_OK) {
        return false;
    }

    for (uint32_t i = 0; i < sg_chatbot_album.count; ++i) {
        if (strcmp(sg_chatbot_album.items[i].name, name) == 0) {
            width  = sg_chatbot_album.items[i].width;
            height = sg_chatbot_album.items[i].height;
            break;
        }
    }

    TAL_IMAGE_JPEG_SCALE_IN_T in = {
        .method = TAL_IMAGE_SCALE_MTH_NEAREST,
        .mode   = TAL_IMAGE_SCALE_MODE_SIZE,
        .data   = data,
        .size   = size,
    };
    if (width == 0U || height == 0U) {
        in.out_width  = max_size;
        in.out_height = max_size;
    } else if (width >= height) {
        in.out_width  = max_size;
        in.out_height = (uint32_t)height * max_size / width;
    } else {
        in.out_height = max_size;
        in.out_width  = (uint32_t)width * max_size / height;
    }

    OPERATE_RET rt = tal_image_jpeg_scale_rgb565(&in, out);
    image_album_free_file_data(data);
    return (rt == OPRT_OK);
}

static void __album_draw(uint32_t index)
{
    if (index >= sg_chatbot_album.count) {
        return;
    }

    TAL_IMAGE_SCALE_OUT_T out = {0};
    if (!__album_decode(sg_chatbot_album.items[index].name, ALBUM_PREVIEW_SIZE, &out)) {
        PR_WARN("chatbot album decode failed");
        return;
    }

    lv_vendor_disp_lock();
    tal_image_scale_buf_free(&sg_chatbot_album.preview);
    sg_chatbot_album.preview = out;
    lv_canvas_set_buffer(sg_chatbot_album.canvas, out.buf, out.width, out.height, LV_COLOR_FORMAT_RGB565);
    lv_obj_align(sg_chatbot_album.canvas, LV_ALIGN_CENTER, 0, 6);
    lv_obj_clear_flag(sg_chatbot_album.canvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(sg_chatbot_album.empty_icon, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(sg_chatbot_album.empty_text, LV_OBJ_FLAG_HIDDEN);

    char text[32];
    snprintf(text, sizeof(text), "相册  %u / %u", (unsigned)(index + 1U), (unsigned)sg_chatbot_album.count);
    lv_label_set_text(sg_chatbot_album.counter, text);
    if (sg_chatbot_album.count > 1U) {
        lv_obj_clear_flag(sg_chatbot_album.prev, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(sg_chatbot_album.next, LV_OBJ_FLAG_HIDDEN);
    }
    lv_vendor_disp_unlock();
    lv_vendor_wake();
}

static void __album_open(void)
{
    __camera_suspend();
    __album_scan();
    sg_chatbot_album.index = 0U;
    lv_vendor_disp_lock();
    lv_obj_add_flag(sg_chatbot_album.entry, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(sg_chatbot_album.page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(sg_chatbot_album.page);

    if (sg_chatbot_album.count == 0U) {
        lv_canvas_set_buffer(sg_chatbot_album.canvas, &sg_empty_canvas, 2, 1, LV_COLOR_FORMAT_RGB565);
        lv_obj_add_flag(sg_chatbot_album.canvas, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(sg_chatbot_album.counter, "相册  0 张");
        lv_label_set_text(sg_chatbot_album.empty_text, "还没有照片\n轻触相机拍一张吧");
        lv_obj_clear_flag(sg_chatbot_album.empty_icon, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(sg_chatbot_album.empty_text, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(sg_chatbot_album.prev, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(sg_chatbot_album.next, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(sg_chatbot_album.empty_icon, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(sg_chatbot_album.empty_text, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(sg_chatbot_album.canvas, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(sg_chatbot_album.prev, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(sg_chatbot_album.next, LV_OBJ_FLAG_HIDDEN);
    }
    lv_vendor_disp_unlock();
    if (sg_chatbot_album.count > 0U) {
        __album_draw(0U);
    } else {
        PR_NOTICE("chatbot album is empty");
        lv_vendor_wake();
    }
}

static void __album_close(void)
{
    bool resume_camera = sg_chatbot_camera.suspended;

    lv_vendor_disp_lock();
    lv_obj_add_flag(sg_chatbot_album.page, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_buffer(sg_chatbot_album.canvas, &sg_empty_canvas, 2, 1, LV_COLOR_FORMAT_RGB565);
    if (resume_camera) {
        lv_obj_add_flag(sg_chatbot_album.entry, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(sg_chatbot_album.entry, LV_OBJ_FLAG_HIDDEN);
    }
    lv_vendor_disp_unlock();
    tal_image_scale_buf_free(&sg_chatbot_album.preview);

    if (resume_camera) {
        __camera_resume();
    } else {
        lv_vendor_wake();
    }
}

static void __album_step(int32_t delta)
{
    if (sg_chatbot_album.count <= 1U) {
        return;
    }

    int32_t next = (int32_t)sg_chatbot_album.index + delta;
    if (next < 0) {
        next = (int32_t)sg_chatbot_album.count - 1;
    }
    if (next >= (int32_t)sg_chatbot_album.count) {
        next = 0;
    }
    sg_chatbot_album.index = (uint32_t)next;
    __album_draw(sg_chatbot_album.index);
}

static void __album_entry_clicked(lv_event_t *event)
{
    (void)event;
    ai_ui_notify_action(AI_UI_ACT_OPEN_ALBUM, NULL, 0);
}

static void __album_close_clicked(lv_event_t *event)
{
    (void)event;
    ai_ui_notify_action(AI_UI_ACT_CLOSE_ALBUM, NULL, 0);
}

static void __album_prev_clicked(lv_event_t *event)
{
    (void)event;
    ai_ui_notify_action(AI_UI_ACT_VIEW_PREV_IMG, NULL, 0);
}

static void __album_next_clicked(lv_event_t *event)
{
    (void)event;
    ai_ui_notify_action(AI_UI_ACT_VIEW_NEXT_IMG, NULL, 0);
}

static void __album_gesture(lv_event_t *event)
{
    (void)event;
    lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
    if (dir == LV_DIR_LEFT) {
        ai_ui_notify_action(AI_UI_ACT_VIEW_NEXT_IMG, NULL, 0);
    } else if (dir == LV_DIR_RIGHT) {
        ai_ui_notify_action(AI_UI_ACT_VIEW_PREV_IMG, NULL, 0);
    }
}

static OPERATE_RET __album_page_open(void *arg)
{
    (void)arg;
    __album_open();
    return OPRT_OK;
}

static OPERATE_RET __album_page_close(void)
{
    __album_close();
    return OPRT_OK;
}

static OPERATE_RET __album_page_prev(void)
{
    __album_step(-1);
    return OPRT_OK;
}

static OPERATE_RET __album_page_next(void)
{
    __album_step(1);
    return OPRT_OK;
}

static void __camera_save_toast_timeout(lv_timer_t *timer)
{
    (void)timer;
    if (sg_chatbot_camera.save_toast != NULL) {
        lv_obj_add_flag(sg_chatbot_camera.save_toast, LV_OBJ_FLAG_HIDDEN);
    }
}

static void __disp_set_thumbnail_jpeg(uint8_t *jpeg, uint32_t len)
{
    if (jpeg == NULL || len == 0U) {
        return;
    }

    TAL_IMAGE_JPEG_SCALE_IN_T in = {
        .method     = TAL_IMAGE_SCALE_MTH_NEAREST,
        .mode       = TAL_IMAGE_SCALE_MODE_SIZE,
        .data       = jpeg,
        .size       = len,
        .out_width  = ALBUM_THUMB_SIZE,
        .out_height = ALBUM_THUMB_SIZE,
    };
    TAL_IMAGE_SCALE_OUT_T out = {0};
    if (tal_image_jpeg_scale_rgb565(&in, &out) != OPRT_OK) {
        return;
    }

    lv_vendor_disp_lock();
    if (sg_chatbot_camera.page_thumb_canvas != NULL) {
        lv_canvas_set_buffer(sg_chatbot_camera.page_thumb_canvas, &sg_empty_canvas, 2, 1, LV_COLOR_FORMAT_RGB565);
    }
    tal_image_scale_buf_free(&sg_chatbot_album.thumb);
    sg_chatbot_album.thumb = out;

    if (sg_chatbot_camera.page_thumb_canvas != NULL) {
        lv_canvas_set_buffer(sg_chatbot_camera.page_thumb_canvas, out.buf, out.width, out.height,
                             LV_COLOR_FORMAT_RGB565);
        lv_obj_center(sg_chatbot_camera.page_thumb_canvas);
        lv_obj_add_flag(sg_chatbot_camera.page_thumb_icon, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(sg_chatbot_camera.page_thumb_canvas, LV_OBJ_FLAG_HIDDEN);
    }

    if (sg_chatbot_camera.save_toast != NULL) {
        lv_obj_clear_flag(sg_chatbot_camera.save_toast, LV_OBJ_FLAG_HIDDEN);
        if (sg_chatbot_camera.save_toast_timer == NULL) {
            sg_chatbot_camera.save_toast_timer =
                lv_timer_create(__camera_save_toast_timeout, 1600, NULL);
        } else {
            lv_timer_reset(sg_chatbot_camera.save_toast_timer);
        }
    }
    lv_vendor_disp_unlock();
    lv_vendor_wake();
}

static lv_obj_t *__album_icon_button(lv_obj_t *parent, lv_align_t align, lv_coord_t x_ofs, lv_coord_t y_ofs,
                                     lv_coord_t size, const char *symbol)
{
    lv_obj_t *button = __overlay_button(parent, align, x_ofs, y_ofs, size);
    __icon_label(button, symbol, lv_color_white());
    return button;
}

static void __album_init(lv_obj_t *screen)
{
    sg_chatbot_album.entry = __square_button(screen, LV_ALIGN_BOTTOM_MID, CAMERA_ENTRY_X_OFFSET,
                                            -CAMERA_BUTTON_BOTTOM_MARGIN, CAMERA_BUTTON_SIZE);
    lv_obj_set_style_bg_color(sg_chatbot_album.entry, lv_color_white(), 0);
    lv_obj_set_style_border_color(sg_chatbot_album.entry, lv_color_hex(0x808080), 0);
    lv_obj_set_style_border_width(sg_chatbot_album.entry, 1, 0);
    lv_obj_add_event_cb(sg_chatbot_album.entry, __album_entry_clicked, LV_EVENT_CLICKED, NULL);

    sg_chatbot_album.thumb_icon = lv_img_create(sg_chatbot_album.entry);
    lv_img_set_src(sg_chatbot_album.thumb_icon, &icon_photo_app);
    lv_obj_set_style_img_recolor(sg_chatbot_album.thumb_icon, lv_color_black(), 0);
    lv_obj_set_style_img_recolor_opa(sg_chatbot_album.thumb_icon, LV_OPA_COVER, 0);
    lv_obj_center(sg_chatbot_album.thumb_icon);



    sg_chatbot_album.page = lv_obj_create(screen);
    lv_obj_remove_style_all(sg_chatbot_album.page);
    lv_obj_set_size(sg_chatbot_album.page, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(sg_chatbot_album.page, 0, 0);
    lv_obj_set_style_bg_color(sg_chatbot_album.page, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(sg_chatbot_album.page, LV_OPA_COVER, 0);
    lv_obj_clear_flag(sg_chatbot_album.page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(sg_chatbot_album.page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(sg_chatbot_album.page, LV_OBJ_FLAG_HIDDEN);

    sg_chatbot_album.canvas = lv_canvas_create(sg_chatbot_album.page);
    lv_obj_remove_style_all(sg_chatbot_album.canvas);
    lv_canvas_set_buffer(sg_chatbot_album.canvas, &sg_empty_canvas, 2, 1, LV_COLOR_FORMAT_RGB565);
    lv_obj_align(sg_chatbot_album.canvas, LV_ALIGN_CENTER, 0, 6);

    sg_chatbot_album.counter = lv_label_create(sg_chatbot_album.page);
    lv_obj_set_style_text_color(sg_chatbot_album.counter, lv_color_white(), 0);
    lv_obj_set_style_bg_color(sg_chatbot_album.counter, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(sg_chatbot_album.counter, LV_OPA_60, 0);
    lv_obj_set_style_radius(sg_chatbot_album.counter, 14, 0);
    lv_obj_set_style_pad_hor(sg_chatbot_album.counter, 12, 0);
    lv_obj_set_style_pad_ver(sg_chatbot_album.counter, 5, 0);
    lv_label_set_text(sg_chatbot_album.counter, "相册  0 张");
    lv_obj_align(sg_chatbot_album.counter, LV_ALIGN_TOP_MID, 0, ALBUM_HEADER_TOP);

    sg_chatbot_album.empty_icon = lv_label_create(sg_chatbot_album.page);
    lv_obj_set_style_text_font(sg_chatbot_album.empty_icon, ai_ui_get_icon_font(), 0);
    lv_obj_set_style_text_color(sg_chatbot_album.empty_icon, lv_color_hex(0x777777), 0);
    lv_label_set_text(sg_chatbot_album.empty_icon, FONT_AWESOME_IMAGE);
    lv_obj_align(sg_chatbot_album.empty_icon, LV_ALIGN_CENTER, 0, -34);

    sg_chatbot_album.empty_text = lv_label_create(sg_chatbot_album.page);
    lv_obj_set_width(sg_chatbot_album.empty_text, 220);
    lv_obj_set_style_text_align(sg_chatbot_album.empty_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(sg_chatbot_album.empty_text, lv_color_hex(0xBBBBBB), 0);
    lv_label_set_text(sg_chatbot_album.empty_text, "还没有照片\n轻触相机拍一张吧");
    lv_obj_align(sg_chatbot_album.empty_text, LV_ALIGN_CENTER, 0, 52);

    sg_chatbot_album.prev = __album_icon_button(sg_chatbot_album.page, LV_ALIGN_LEFT_MID, 20, 0,
                                                ALBUM_CONTROL_SIZE, FONT_AWESOME_PREV);
    lv_obj_add_event_cb(sg_chatbot_album.prev, __album_prev_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(sg_chatbot_album.prev, LV_OBJ_FLAG_HIDDEN);

    sg_chatbot_album.next = __album_icon_button(sg_chatbot_album.page, LV_ALIGN_RIGHT_MID, -20, 0,
                                                ALBUM_CONTROL_SIZE, FONT_AWESOME_NEXT);
    lv_obj_add_event_cb(sg_chatbot_album.next, __album_next_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(sg_chatbot_album.next, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *close = __album_icon_button(sg_chatbot_album.page, LV_ALIGN_TOP_LEFT, 60, 60,
                                          CAMERA_PAGE_BUTTON_SIZE, FONT_AWESOME_XMARK);
    lv_obj_add_event_cb(close, __album_close_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(sg_chatbot_album.page, __album_gesture, LV_EVENT_GESTURE, NULL);

    AI_UI_PAGE_INTFS_T page_intfs = {0};
    page_intfs.open  = __album_page_open;
    page_intfs.close = __album_page_close;
    page_intfs.prev  = __album_page_prev;
    page_intfs.next  = __album_page_next;
    ai_ui_page_register(AI_UI_PAGE_ALBUM_VIEW, &page_intfs);

    PR_NOTICE("Chatbot album ready");
}
#endif

void ai_ui_chatbot_camera_init(lv_obj_t *screen)
{
    if (sg_chatbot_camera.lock == NULL) {
        tal_mutex_create_init(&sg_chatbot_camera.lock);
    }

    sg_chatbot_camera.entry = __round_button(screen, LV_ALIGN_BOTTOM_MID, -CAMERA_ENTRY_X_OFFSET,
                                             -CAMERA_BUTTON_BOTTOM_MARGIN);
    lv_obj_add_event_cb(sg_chatbot_camera.entry, __camera_entry_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *icon = lv_img_create(sg_chatbot_camera.entry);
    lv_img_set_src(icon, &icon_camera_app);
    lv_obj_set_style_img_recolor(icon, lv_color_black(), 0);
    lv_obj_set_style_img_recolor_opa(icon, LV_OPA_COVER, 0);
    lv_obj_center(icon);

#if CHATBOT_ALBUM_ENABLED
    __album_init(screen);
#endif

    sg_chatbot_camera.page = lv_obj_create(screen);
    lv_obj_remove_style_all(sg_chatbot_camera.page);
    lv_obj_set_size(sg_chatbot_camera.page, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(sg_chatbot_camera.page, 0, 0);
    lv_obj_set_style_bg_color(sg_chatbot_camera.page, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(sg_chatbot_camera.page, LV_OPA_COVER, 0);
    lv_obj_clear_flag(sg_chatbot_camera.page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(sg_chatbot_camera.page, LV_OBJ_FLAG_HIDDEN);
    sg_chatbot_camera.canvas = lv_canvas_create(sg_chatbot_camera.page);
    lv_obj_remove_style_all(sg_chatbot_camera.canvas);
    lv_canvas_set_buffer(sg_chatbot_camera.canvas, &sg_empty_canvas, 2, 1, LV_COLOR_FORMAT_RGB565);
    lv_obj_center(sg_chatbot_camera.canvas);

    lv_obj_t *title = lv_label_create(sg_chatbot_camera.page);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_bg_color(title, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(title, LV_OPA_60, 0);
    lv_obj_set_style_radius(title, 14, 0);
    lv_obj_set_style_pad_hor(title, 12, 0);
    lv_obj_set_style_pad_ver(title, 5, 0);
    lv_label_set_text(title, "相机");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, CAMERA_TITLE_TOP_OFFSET);

    lv_obj_t *close = __overlay_button(sg_chatbot_camera.page, LV_ALIGN_TOP_LEFT, 60, 60,
                                       CAMERA_PAGE_BUTTON_SIZE);
    lv_obj_add_event_cb(close, __camera_close_clicked, LV_EVENT_CLICKED, NULL);
    __icon_label(close, FONT_AWESOME_XMARK, lv_color_white());

#if defined(ENABLE_CAMERA_2) && (ENABLE_CAMERA_2 == 1)
    lv_obj_t *switch_btn = __overlay_button(sg_chatbot_camera.page, LV_ALIGN_BOTTOM_RIGHT, -60, -60,
                                           CAMERA_PAGE_BUTTON_SIZE);
    lv_obj_add_event_cb(switch_btn, __camera_switch_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *switch_label = lv_label_create(switch_btn);
    lv_obj_set_style_text_font(switch_label, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(switch_label, lv_color_white(), 0);
    lv_label_set_text(switch_label, LV_SYMBOL_REFRESH);
    lv_obj_center(switch_label);
#endif

#if CHATBOT_CAMERA_PHOTO_ENABLED
    lv_obj_t *shutter = __round_button_style(sg_chatbot_camera.page, LV_ALIGN_BOTTOM_MID, 0,
                                             -CAMERA_CONTROL_BOTTOM_MARGIN, CAMERA_SHUTTER_SIZE,
                                             lv_color_black(), LV_OPA_COVER, lv_color_white());
    lv_obj_set_style_border_width(shutter, 4, 0);
    lv_obj_add_event_cb(shutter, __camera_shutter_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *shutter_inner = lv_obj_create(shutter);
    lv_obj_set_size(shutter_inner, CAMERA_SHUTTER_SIZE - 12, CAMERA_SHUTTER_SIZE - 12);
    lv_obj_set_style_radius(shutter_inner, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(shutter_inner, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(shutter_inner, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(shutter_inner, 0, 0);
    lv_obj_set_style_pad_all(shutter_inner, 0, 0);
    lv_obj_clear_flag(shutter_inner, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(shutter_inner, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(shutter_inner);

    sg_chatbot_camera.save_toast = lv_label_create(sg_chatbot_camera.page);
    lv_obj_set_style_text_color(sg_chatbot_camera.save_toast, lv_color_white(), 0);
    lv_obj_set_style_bg_color(sg_chatbot_camera.save_toast, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(sg_chatbot_camera.save_toast, LV_OPA_70, 0);
    lv_obj_set_style_radius(sg_chatbot_camera.save_toast, 14, 0);
    lv_obj_set_style_pad_hor(sg_chatbot_camera.save_toast, 12, 0);
    lv_obj_set_style_pad_ver(sg_chatbot_camera.save_toast, 5, 0);
    lv_label_set_text(sg_chatbot_camera.save_toast, "已保存到相册");
    lv_obj_align(sg_chatbot_camera.save_toast, LV_ALIGN_BOTTOM_MID, 0, -104);
    lv_obj_add_flag(sg_chatbot_camera.save_toast, LV_OBJ_FLAG_HIDDEN);

#if CHATBOT_ALBUM_ENABLED
    sg_chatbot_camera.page_thumb_btn = __square_button(sg_chatbot_camera.page, LV_ALIGN_BOTTOM_LEFT, 0, 0,
                                                        CAMERA_THUMB_BUTTON_SIZE);
    lv_obj_align_to(sg_chatbot_camera.page_thumb_btn, shutter, LV_ALIGN_OUT_LEFT_MID, -24, 0);
    lv_obj_add_event_cb(sg_chatbot_camera.page_thumb_btn, __album_entry_clicked, LV_EVENT_CLICKED, NULL);


    sg_chatbot_camera.page_thumb_icon = lv_img_create(sg_chatbot_camera.page_thumb_btn);
    lv_img_set_src(sg_chatbot_camera.page_thumb_icon, &icon_photo_app);
    lv_obj_set_style_img_recolor(sg_chatbot_camera.page_thumb_icon, lv_color_white(), 0);
    lv_obj_set_style_img_recolor_opa(sg_chatbot_camera.page_thumb_icon, LV_OPA_COVER, 0);
    lv_obj_center(sg_chatbot_camera.page_thumb_icon);

    sg_chatbot_camera.page_thumb_canvas = lv_canvas_create(sg_chatbot_camera.page_thumb_btn);
    lv_obj_remove_style_all(sg_chatbot_camera.page_thumb_canvas);
    lv_canvas_set_buffer(sg_chatbot_camera.page_thumb_canvas, &sg_empty_canvas, 2, 1, LV_COLOR_FORMAT_RGB565);
    lv_obj_center(sg_chatbot_camera.page_thumb_canvas);
    lv_obj_add_flag(sg_chatbot_camera.page_thumb_canvas, LV_OBJ_FLAG_HIDDEN);
#endif /* CHATBOT_ALBUM_ENABLED */

    sg_chatbot_camera.ai_btn = __overlay_button(sg_chatbot_camera.page, LV_ALIGN_TOP_RIGHT, -60, 60,
                                               CAMERA_PAGE_BUTTON_SIZE);
    lv_obj_set_style_border_width(sg_chatbot_camera.ai_btn, 0, 0);
    lv_obj_set_style_bg_opa(sg_chatbot_camera.ai_btn, LV_OPA_50, 0);
    lv_obj_add_event_cb(sg_chatbot_camera.ai_btn, __camera_ai_clicked, LV_EVENT_CLICKED, NULL);
    sg_chatbot_camera.ai_icon = lv_img_create(sg_chatbot_camera.ai_btn);
    lv_img_set_src(sg_chatbot_camera.ai_icon, &icon_ai_camera_off);
    lv_obj_center(sg_chatbot_camera.ai_icon);
    __camera_ai_apply(false);
#endif /* CHATBOT_CAMERA_PHOTO_ENABLED */

    AI_UI_CAMERA_INTFS_T intfs = {0};
    intfs.disp_open            = __camera_open;
    intfs.disp_yuv_flush       = __camera_flush;
#if CHATBOT_ALBUM_ENABLED
    intfs.disp_set_thumbnail_jpeg = __disp_set_thumbnail_jpeg;
#endif
    intfs.disp_close           = __camera_close;
    ai_ui_camera_register(&intfs);
}

#endif
