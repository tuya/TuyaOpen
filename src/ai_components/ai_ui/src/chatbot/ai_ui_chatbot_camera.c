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
#include "ai_ui_icon_font.h"
#include "font_awesome_symbols.h"
#include "lv_vendor.h"

LV_IMG_DECLARE(icon_camera_app);

#define PREVIEW_MAX_WIDTH           AI_UI_CAMERA_PREVIEW_MAX_WIDTH
#define CAMERA_BUTTON_SIZE          48
#define CAMERA_BUTTON_BOTTOM_MARGIN AI_UI_CAMERA_BUTTON_BOTTOM_MARGIN

static struct {
    lv_obj_t *entry;
    lv_obj_t *page;
    lv_obj_t *canvas;
    uint8_t  *front;
    uint8_t  *back;
    uint16_t  width;
    uint16_t  height;
    bool      active;
    bool      error_reported;
    uint32_t  frames;
} sg_chatbot_camera;
static uint32_t sg_empty_canvas;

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

static void __camera_open(void)
{
    lv_vendor_disp_lock();
    sg_chatbot_camera.active         = true;
    sg_chatbot_camera.frames         = 0U;
    sg_chatbot_camera.error_reported = false;
    lv_obj_add_flag(sg_chatbot_camera.entry, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(sg_chatbot_camera.page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(sg_chatbot_camera.page);
    lv_vendor_disp_unlock();
    lv_vendor_wake();
    PR_NOTICE("Chatbot camera preview opened");
}

static void __camera_flush(AI_UI_VIDEO_T *video)
{
    if (!sg_chatbot_camera.active || video == NULL || video->frame == NULL || video->width == 0U ||
        video->height == 0U) {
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
    ++sg_chatbot_camera.frames;
    if (sg_chatbot_camera.frames == 1U || (sg_chatbot_camera.frames % 120U) == 0U) {
        PR_NOTICE("Chatbot preview frame %u: %ux%u", sg_chatbot_camera.frames, width, height);
    }
}

static void __camera_close(void)
{
    lv_vendor_disp_lock();
    sg_chatbot_camera.active = false;
    lv_obj_add_flag(sg_chatbot_camera.page, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_buffer(sg_chatbot_camera.canvas, &sg_empty_canvas, 2, 1, LV_COLOR_FORMAT_RGB565);
    lv_obj_clear_flag(sg_chatbot_camera.entry, LV_OBJ_FLAG_HIDDEN);
    lv_vendor_disp_unlock();
    lv_vendor_wake();
    tal_free(sg_chatbot_camera.front);
    tal_free(sg_chatbot_camera.back);
    sg_chatbot_camera.front  = NULL;
    sg_chatbot_camera.back   = NULL;
    sg_chatbot_camera.width  = 0U;
    sg_chatbot_camera.height = 0U;
    PR_NOTICE("Chatbot camera preview closed");
}

static lv_obj_t *__camera_button(lv_obj_t *parent)
{
    lv_obj_t *button = lv_obj_create(parent);
    lv_obj_set_size(button, CAMERA_BUTTON_SIZE, CAMERA_BUTTON_SIZE);
    lv_obj_align(button, LV_ALIGN_BOTTOM_MID, 0, -CAMERA_BUTTON_BOTTOM_MARGIN);
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_set_style_bg_color(button, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(0x808080), 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(button, 8);
    return button;
}

void ai_ui_chatbot_camera_init(lv_obj_t *screen)
{
    sg_chatbot_camera.entry = __camera_button(screen);
    lv_obj_add_event_cb(sg_chatbot_camera.entry, __camera_entry_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *icon = lv_img_create(sg_chatbot_camera.entry);
    lv_img_set_src(icon, &icon_camera_app);
    lv_obj_set_style_img_recolor(icon, lv_color_black(), 0);
    lv_obj_set_style_img_recolor_opa(icon, LV_OPA_COVER, 0);
    lv_obj_center(icon);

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
    lv_obj_t *close = __camera_button(sg_chatbot_camera.page);
    lv_obj_add_event_cb(close, __camera_close_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *close_icon = lv_label_create(close);
    lv_obj_set_style_text_font(close_icon, ai_ui_get_icon_font(), 0);
    lv_obj_set_style_text_color(close_icon, lv_color_black(), 0);
    lv_label_set_text(close_icon, FONT_AWESOME_XMARK);
    lv_obj_center(close_icon);

    AI_UI_CAMERA_INTFS_T intfs = {0};
    intfs.disp_open            = __camera_open;
    intfs.disp_yuv_flush       = __camera_flush;
    intfs.disp_close           = __camera_close;
    ai_ui_camera_register(&intfs);
}

#endif
