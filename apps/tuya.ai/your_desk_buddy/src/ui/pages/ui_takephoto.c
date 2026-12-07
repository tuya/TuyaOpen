#include "ui_takephoto.h"
#include "ui_app.h"
#include "components/ui_page_input.h"
#include "components/ui_status_bar.h"
#include "components/ui_icon.h"
#include "tal_api.h"
#include "lv_vendor.h"
#include <stdatomic.h>
#include <string.h>

#ifdef ENABLE_DESK_BUDDY_CAMERA
#include "ai_picture.h"
#include "image_album_scan.h"
#include "image_album_thumb.h"
#include "tkl_memory.h"
#endif

LV_FONT_DECLARE(ui_font_sensor_20);
LV_FONT_DECLARE(ui_font_vision_16);

enum {
    PREVIEW_WIDTH = 248,
    PREVIEW_HEIGHT = 160,
    PREVIEW_TOP = 104,
    AUTO_FLASH_MS = 150,
    ALBUM_THUMB_SIDE = 48,
    ALBUM_DISPLAY_SIDE = 48,
    SAVED_MESSAGE_MS = 2000,
};

static lv_obj_t *root;
static lv_obj_t *preview_image;
static lv_obj_t *message_label;
static lv_obj_t *message_area;
static char message_text[1024];
static lv_obj_t *capture;
static lv_obj_t *rotate;
static lv_obj_t *flash_toggle;
#ifdef ENABLE_DESK_BUDDY_CAMERA
static lv_obj_t *album;
static lv_obj_t *album_image;
static lv_obj_t *album_placeholder;
static lv_image_dsc_t album_image_dsc;
static uint16_t album_pixels[ALBUM_THUMB_SIDE * ALBUM_THUMB_SIDE];
static atomic_bool album_thumb_dirty;
#endif
static lv_obj_t *flash_icon;
static lv_obj_t *flash_drawer;
static lv_obj_t *flash_options[UI_TAKEPHOTO_FLASH_ON + 1];
static UI_TAKEPHOTO_FLASH_T flash_mode = UI_TAKEPHOTO_FLASH_OFF;
static UI_PAGE_INPUT_T input;
static UI_TAKEPHOTO_ACTION_CB action_cb;
static void (*visible_cb)(bool visible);
static void (*flash_output)(bool on);
static lv_timer_t *flash_timer;
static lv_timer_t *message_timer;
static const uint8_t empty_pixel[4];
static const lv_image_dsc_t empty_preview = {
    .header.magic = LV_IMAGE_HEADER_MAGIC,
    .header.cf = LV_COLOR_FORMAT_ARGB8888,
    .header.w = 1, .header.h = 1, .header.stride = 4,
    .data_size = sizeof(empty_pixel), .data = empty_pixel,
};

static void apply_flash_output(bool on)
{
    if (flash_timer != NULL) lv_timer_pause(flash_timer);
    if (flash_output != NULL) flash_output(on);
}

static void auto_flash_end(lv_timer_t *timer)
{
    (void)timer;
    apply_flash_output(false);
}

static void message_timeout(lv_timer_t *timer)
{
    lv_timer_pause(timer);
    ui_takephoto_set_message("");
}

static void page_deleted(lv_event_t *event)
{
    (void)event;
    apply_flash_output(false);
    if (flash_timer != NULL) {
        lv_timer_delete(flash_timer);
        flash_timer = NULL;
    }
    if (message_timer != NULL) {
        lv_timer_delete(message_timer);
        message_timer = NULL;
    }
    if (visible_cb != NULL) visible_cb(false);
    ui_page_input_destroy(&input);
    root = NULL;
    preview_image = NULL;
    message_label = NULL;
#ifdef ENABLE_DESK_BUDDY_CAMERA
    album_image = NULL;
    album_placeholder = NULL;
#endif
}

static void set_drawer_open(bool open);

static void button_clicked(lv_event_t *event)
{
    UI_TAKEPHOTO_ACTION_T action = (UI_TAKEPHOTO_ACTION_T)(uintptr_t)lv_event_get_user_data(event);
    if (!lv_obj_has_flag(flash_drawer, LV_OBJ_FLAG_HIDDEN)) set_drawer_open(false);
    lv_group_focus_obj(lv_event_get_current_target(event));
    if (action == UI_TAKEPHOTO_CAPTURE && flash_mode == UI_TAKEPHOTO_FLASH_AUTO && flash_output != NULL) {
        if (flash_timer == NULL) flash_timer = lv_timer_create(auto_flash_end, AUTO_FLASH_MS, NULL);
        if (flash_timer != NULL) {
            flash_output(true);
            lv_timer_reset(flash_timer);
            lv_timer_resume(flash_timer);
        }
    }
    PR_NOTICE("[TAKEPHOTO] %s requested", action == UI_TAKEPHOTO_CAPTURE ? "capture" : "rotate");
    if (action_cb != NULL) action_cb(action);
}

static lv_obj_t *make_button(lv_obj_t *parent, int width, int height)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button, width, height);
    lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x0F766E), LV_STATE_FOCUSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_STATE_FOCUSED);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    return button;
}

#ifdef ENABLE_DESK_BUDDY_CAMERA
static void album_clicked(lv_event_t *event)
{
    (void)event;
    ui_app_show_page(UI_APP_ALBUM);
}

static void album_thumb_display(bool available)
{
    lv_vendor_disp_lock();
    if (album_image != NULL && album_placeholder != NULL) {
        if (available) {
            lv_image_cache_drop(&album_image_dsc);
            lv_image_set_src(album_image, &album_image_dsc);
            lv_obj_set_size(album_image, ALBUM_DISPLAY_SIDE, ALBUM_DISPLAY_SIDE);
            lv_image_set_inner_align(album_image, LV_IMAGE_ALIGN_STRETCH);
            lv_obj_center(album_image);
            lv_obj_remove_flag(album_image, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(album_placeholder, LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(album_image);
        } else {
            lv_obj_remove_state(album, LV_STATE_FOCUSED | LV_STATE_FOCUS_KEY);
            lv_image_set_src(album_image, NULL);
            lv_obj_add_flag(album_image, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(album_placeholder, LV_OBJ_FLAG_HIDDEN);
        }
    }
    lv_vendor_disp_unlock();
    lv_vendor_wake();
}

static void album_thumb_refresh(void)
{
    ALBUM_THUMB_T thumbnail = {0};
    bool available = false;
    char *album_name = ai_picture_get_album_name();
    IMAGE_ALBUM_HANDLE album_handle = image_album_find_by_name(album_name);
    IMAGE_ALBUM_SCAN_HANDLE scan = NULL;

    if (album_handle != NULL &&
        image_album_scan_init(album_name, AI_PICTURE_GET_STORAGE_TP, &scan) == OPRT_OK) {
        if (image_album_scan_get_count(scan) > 0U) {
            const IMAGE_ALBUM_SORT_OPT_T sort = {IMAGE_ALBUM_SORT_SAVE_SEQ, IMAGE_ALBUM_SORT_DESC};
            ALBUM_IMAGE_ITEM_T item;
            if (image_album_scan_set_sort(scan, &sort) == OPRT_OK &&
                image_album_scan_next(scan, &item) == OPRT_OK) {
                const ALBUM_THUMB_CFG_T cfg = {
                    ALBUM_THUMB_SIDE, ALBUM_THUMB_SIDE, ALBUM_THUMB_FMT_RGB565, ALBUM_THUMB_FIT_COVER,
                };
                if (album_thumb_get(album_handle, item.filename, AI_PICTURE_GET_STORAGE_TP,
                                    &cfg, &thumbnail) == OPRT_OK &&
                    thumbnail.width == ALBUM_THUMB_SIDE && thumbnail.height == ALBUM_THUMB_SIDE &&
                    thumbnail.size <= sizeof(album_pixels) &&
                    tkl_system_psram_memcpy(album_pixels, thumbnail.buf, thumbnail.size) != NULL) {
                    album_image_dsc = (lv_image_dsc_t){
                        .header.magic = LV_IMAGE_HEADER_MAGIC,
                        .header.cf = LV_COLOR_FORMAT_RGB565,
                        .header.w = ALBUM_THUMB_SIDE,
                        .header.h = ALBUM_THUMB_SIDE,
                        .header.stride = ALBUM_THUMB_SIDE * sizeof(uint16_t),
                        .data_size = sizeof(album_pixels),
                        .data = (const uint8_t *)album_pixels,
                    };
                    available = true;
                }
            }
        }
        image_album_scan_deinit(scan);
    }
    album_thumb_free(&thumbnail);
    album_thumb_display(available);
}

void ui_takephoto_photo_saved(void)
{
    atomic_store(&album_thumb_dirty, true);
}

void ui_takephoto_poll(void)
{
    if (atomic_exchange(&album_thumb_dirty, false)) album_thumb_refresh();
}
#endif

static lv_obj_t *photo_button(UI_ICON_ID_T icon, int size, UI_TAKEPHOTO_ACTION_T action)
{
    lv_obj_t *button = make_button(root, size, size);
    lv_obj_set_ext_click_area(button, 8);
    lv_obj_center(ui_icon_create(button, icon));
    lv_obj_add_event_cb(button, button_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)action);
    lv_group_add_obj(input.group, button);
    return button;
}

static void set_drawer_open(bool open)
{
    lv_group_focus_obj(flash_toggle);
    if (open) {
        lv_group_remove_obj(capture);
        lv_group_remove_obj(rotate);
#ifdef ENABLE_DESK_BUDDY_CAMERA
        lv_group_remove_obj(album);
#endif
        lv_obj_remove_flag(flash_drawer, LV_OBJ_FLAG_HIDDEN);
        for (uint32_t i = 0; i < lv_obj_get_child_count(flash_drawer); ++i) {
            lv_group_add_obj(input.group, lv_obj_get_child(flash_drawer, i));
        }
        lv_group_focus_obj(flash_options[flash_mode]);
    } else {
        for (unsigned i = 0; i < sizeof(flash_options) / sizeof(flash_options[0]); ++i) {
            lv_group_remove_obj(flash_options[i]);
        }
        lv_obj_add_flag(flash_drawer, LV_OBJ_FLAG_HIDDEN);
        lv_group_add_obj(input.group, capture);
        lv_group_add_obj(input.group, rotate);
#ifdef ENABLE_DESK_BUDDY_CAMERA
        lv_group_add_obj(input.group, album);
#endif
    }
}

static void toggle_flash_drawer(lv_event_t *event)
{
    (void)event;
    set_drawer_open(lv_obj_has_flag(flash_drawer, LV_OBJ_FLAG_HIDDEN));
}

static void render_flash_mode(void)
{
    lv_obj_add_state(flash_options[flash_mode], LV_STATE_CHECKED);
    ui_icon_set(flash_icon, flash_mode == UI_TAKEPHOTO_FLASH_OFF ? UI_ICON_FLASH_OFF : UI_ICON_FLASH);
    lv_obj_set_style_text_color(flash_icon, lv_color_hex(flash_mode == UI_TAKEPHOTO_FLASH_OFF ? 0xCBD5E1 :
                                                       flash_mode == UI_TAKEPHOTO_FLASH_AUTO ? 0x5EEAD4 : 0xFBBF24), 0);
}

static void select_flash_mode(lv_event_t *event)
{
    lv_obj_remove_state(flash_options[flash_mode], LV_STATE_CHECKED);
    flash_mode = (UI_TAKEPHOTO_FLASH_T)(uintptr_t)lv_event_get_user_data(event);
    apply_flash_output(flash_mode == UI_TAKEPHOTO_FLASH_ON);
    render_flash_mode();
    set_drawer_open(false);
}

static void create_flash_drawer(void)
{
    flash_toggle = make_button(root, 44, 36);
    lv_obj_align(flash_toggle, LV_ALIGN_TOP_MID, -102, 64);
    lv_obj_set_style_bg_opa(flash_toggle, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(flash_toggle, lv_color_hex(0x1E293B), 0);
    flash_icon = ui_icon_create(flash_toggle, UI_ICON_FLASH_OFF);
    lv_obj_center(flash_icon);
    lv_obj_add_event_cb(flash_toggle, toggle_flash_drawer, LV_EVENT_CLICKED, NULL);
    lv_group_add_obj(input.group, flash_toggle);

    flash_drawer = lv_obj_create(root);
    lv_obj_remove_style_all(flash_drawer);
    lv_obj_remove_flag(flash_drawer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(flash_drawer, 198, 36);
    lv_obj_align(flash_drawer, LV_ALIGN_TOP_MID, 25, 64);
    lv_obj_set_style_radius(flash_drawer, 16, 0);
    lv_obj_set_style_bg_opa(flash_drawer, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(flash_drawer, lv_color_hex(0x1E293B), 0);
    lv_obj_add_flag(flash_drawer, LV_OBJ_FLAG_HIDDEN);

    static const UI_TAKEPHOTO_FLASH_T modes[] = {
        UI_TAKEPHOTO_FLASH_AUTO, UI_TAKEPHOTO_FLASH_ON, UI_TAKEPHOTO_FLASH_OFF,
    };
    static const char *const names[] = {"自动", "开启", "关闭"};
    for (unsigned i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
        lv_obj_t *option = make_button(flash_drawer, 60, 30);
        flash_options[modes[i]] = option;
        lv_obj_align(option, LV_ALIGN_CENTER, ((int32_t)i - 1) * 64, 0);
        lv_obj_set_style_bg_opa(option, LV_OPA_COVER, LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(option, lv_color_hex(0x134E4A), LV_STATE_CHECKED);
        lv_obj_t *label = lv_label_create(option);
        lv_obj_set_style_text_font(label, &ui_font_zh_16, 0);
        lv_label_set_text_static(label, names[i]);
        lv_obj_center(label);
        lv_obj_add_event_cb(option, select_flash_mode, LV_EVENT_CLICKED, (void *)(uintptr_t)modes[i]);
    }
    render_flash_mode();
}

void ui_takephoto_show(void)
{
    apply_flash_output(flash_mode == UI_TAKEPHOTO_FLASH_ON);
    if (root != NULL) {
        lv_obj_remove_flag(root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(root);
        ui_page_input_activate(&input, false);
        ui_status_bar_show();
        if (visible_cb != NULL) visible_cb(true);
#ifdef ENABLE_DESK_BUDDY_CAMERA
        atomic_store(&album_thumb_dirty, true);
#endif
        return;
    }
    root = ui_page_create_root();
    lv_obj_add_event_cb(root, page_deleted, LV_EVENT_DELETE, NULL);
    ui_page_input_init(&input);
    lv_obj_t *preview = lv_obj_create(root);
    lv_obj_remove_style_all(preview);
    lv_obj_set_size(preview, PREVIEW_WIDTH, PREVIEW_HEIGHT);
    lv_obj_align(preview, LV_ALIGN_TOP_MID, 0, PREVIEW_TOP);
    lv_obj_set_style_bg_color(preview, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(preview, LV_OPA_COVER, 0);
    lv_obj_remove_flag(preview, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    preview_image = lv_image_create(preview);
    lv_obj_set_size(preview_image, PREVIEW_WIDTH, PREVIEW_HEIGHT);
    lv_obj_center(preview_image);
    lv_obj_add_flag(preview_image, LV_OBJ_FLAG_HIDDEN);
#ifndef ENABLE_DESK_BUDDY_CAMERA
    lv_obj_t *offline = lv_label_create(preview);
    lv_obj_set_style_text_font(offline, &ui_font_sensor_20, 0);
    lv_obj_set_style_text_color(offline, lv_color_hex(0xCBD5E1), 0);
    lv_label_set_text_static(offline, "摄像头未接入");
    lv_obj_center(offline);
#endif

    message_area = lv_obj_create(root);
    lv_obj_remove_style_all(message_area);
    lv_obj_set_size(message_area, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(message_area, 220, 0);
    lv_obj_set_style_max_height(message_area, 52, 0);
    lv_obj_align(message_area, LV_ALIGN_TOP_MID, 0, 214);
    lv_obj_set_scroll_dir(message_area, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(message_area, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(message_area, lv_color_black(), 0);
    lv_obj_set_style_radius(message_area, 14, 0);
    lv_obj_set_style_pad_all(message_area, 7, 0);
    ui_page_add_settings_swipe(message_area, LV_DIR_RIGHT);
    message_label = lv_label_create(message_area);
    lv_obj_set_width(message_label, LV_SIZE_CONTENT);
    lv_obj_set_style_text_font(message_label, &ui_font_vision_16, 0);
    lv_obj_set_style_text_color(message_label, lv_color_white(), 0);
    lv_obj_set_style_text_align(message_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(message_label, LV_LABEL_LONG_WRAP);
    ui_takephoto_set_message("");
    capture = photo_button(UI_ICON_SHUTTER, 56, UI_TAKEPHOTO_CAPTURE);
    lv_obj_align(capture, LV_ALIGN_BOTTOM_MID, 0, -34);
    rotate = photo_button(UI_ICON_ROTATE, 44, UI_TAKEPHOTO_ROTATE);
    lv_obj_set_style_bg_color(rotate, lv_color_hex(0x2E2E2E), 0);
    lv_obj_set_style_bg_opa(rotate, LV_OPA_COVER, 0);
    lv_obj_align(rotate, LV_ALIGN_BOTTOM_MID, 68, -40);
    create_flash_drawer();
#ifdef ENABLE_DESK_BUDDY_CAMERA
    album = make_button(root, ALBUM_DISPLAY_SIDE, ALBUM_DISPLAY_SIDE);
    lv_obj_set_style_radius(album, 9, 0);
    lv_obj_set_style_bg_opa(album, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(album, lv_color_hex(0x111827), 0);
    lv_obj_set_style_bg_color(album, lv_color_hex(0x111827), LV_STATE_FOCUSED | LV_STATE_FOCUS_KEY);
    lv_obj_set_style_bg_opa(album, LV_OPA_COVER, LV_STATE_FOCUSED | LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_width(album, 0, 0);
    lv_obj_set_style_clip_corner(album, true, 0);
    album_placeholder = lv_label_create(album);
    lv_obj_set_style_text_font(album_placeholder, &ui_font_vision_16, 0);
    lv_label_set_text_static(album_placeholder, "相册");
    lv_obj_center(album_placeholder);
    album_image = lv_image_create(album);
    lv_obj_set_size(album_image, ALBUM_DISPLAY_SIDE, ALBUM_DISPLAY_SIDE);
    lv_image_set_inner_align(album_image, LV_IMAGE_ALIGN_STRETCH);
    lv_obj_center(album_image);
    lv_obj_add_flag(album_image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(album, LV_ALIGN_BOTTOM_MID, -68, -38);
    lv_obj_set_ext_click_area(album, 8);
    lv_obj_add_event_cb(album, album_clicked, LV_EVENT_CLICKED, NULL);
    lv_group_add_obj(input.group, album);
#endif
#ifndef ENABLE_DESK_BUDDY_CAMERA
    lv_obj_add_state(capture, LV_STATE_DISABLED);
    lv_obj_add_state(rotate, LV_STATE_DISABLED);
    lv_obj_add_state(flash_toggle, LV_STATE_DISABLED);
    lv_obj_set_style_opa(capture, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_opa(rotate, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_opa(flash_toggle, LV_OPA_40, LV_STATE_DISABLED);
#else
    lv_group_focus_obj(capture);
#endif
    ui_page_input_activate(&input, false);
    ui_status_bar_show();
    if (visible_cb != NULL) visible_cb(true);
#ifdef ENABLE_DESK_BUDDY_CAMERA
    atomic_store(&album_thumb_dirty, true);
#endif
}

void ui_takephoto_hide(void)
{
    if (root == NULL || lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN)) return;
    if (visible_cb != NULL) visible_cb(false);
    ui_takephoto_set_preview(NULL);
    apply_flash_output(false);
    if (!lv_obj_has_flag(flash_drawer, LV_OBJ_FLAG_HIDDEN)) set_drawer_open(false);
    ui_page_input_deactivate(&input);
    lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
}

void ui_takephoto_set_preview(const lv_image_dsc_t *image)
{
    if (preview_image == NULL) return;
    if (image == NULL) {
        lv_image_set_src(preview_image, &empty_preview);
        lv_obj_add_flag(preview_image, LV_OBJ_FLAG_HIDDEN);
    } else if (lv_image_get_src(preview_image) == image &&
               !lv_obj_has_flag(preview_image, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_invalidate(preview_image);
    } else if (image->header.w != 0U && image->header.h != 0U) {
        lv_image_set_src(preview_image, image);
        /* Round up to cover both axes. The viewport clips the centered image. */
        uint32_t width = image->header.w;
        uint32_t height = image->header.h;
        uint32_t sx = (PREVIEW_WIDTH * LV_SCALE_NONE + width - 1U) / width;
        uint32_t sy = (PREVIEW_HEIGHT * LV_SCALE_NONE + height - 1U) / height;
        lv_obj_set_size(preview_image, image->header.w, image->header.h);
        lv_image_set_pivot(preview_image, image->header.w / 2U, image->header.h / 2U);
        lv_image_set_scale(preview_image, LV_MAX(sx, sy));
        lv_obj_center(preview_image);
        lv_obj_remove_flag(preview_image, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(preview_image);
    }
}

void ui_takephoto_set_action_cb(UI_TAKEPHOTO_ACTION_CB callback)
{
    action_cb = callback;
}

void ui_takephoto_set_visible_cb(void (*callback)(bool visible))
{
    visible_cb = callback;
}

UI_TAKEPHOTO_FLASH_T ui_takephoto_get_flash_mode(void)
{
    return flash_mode;
}

void ui_takephoto_set_flash_output(void (*output)(bool on))
{
    flash_output = output;
}

void ui_takephoto_set_message(const char *message)
{
    if (message_timer != NULL) lv_timer_pause(message_timer);
    message_text[0] = '\0';
    lv_obj_set_width(message_area, LV_SIZE_CONTENT);
    lv_obj_set_width(message_label, LV_SIZE_CONTENT);
    lv_obj_set_scrollbar_mode(message_area, LV_SCROLLBAR_MODE_OFF);
    if (message_label != NULL) lv_obj_scroll_to_y(message_area, 0, LV_ANIM_OFF);
    ui_takephoto_append_message(message, strlen(message));
    if (message != NULL && strcmp(message, "已保存") == 0) {
        if (message_timer == NULL) message_timer = lv_timer_create(message_timeout, SAVED_MESSAGE_MS, NULL);
        if (message_timer != NULL) {
            lv_timer_reset(message_timer);
            lv_timer_resume(message_timer);
        }
    }
}

void ui_takephoto_append_message(const char *message, size_t length)
{
    size_t used = strlen(message_text);
    if (used == 0U && length != 0U) {
        lv_obj_set_width(message_area, 220);
        lv_obj_set_width(message_label, 220);
        lv_obj_set_scrollbar_mode(message_area, LV_SCROLLBAR_MODE_AUTO);
    }
    size_t copy = LV_MIN(length, sizeof(message_text) - used - 1U);
    if (copy < length) {
        while (copy > 0U && ((unsigned char)message[copy] & 0xc0U) == 0x80U) --copy;
    }
    memcpy(message_text + used, message, copy);
    message_text[used + copy] = '\0';
    if (message_label == NULL) return;
    lv_label_set_text(message_label, message_text);
    if (message_text[0]) {
        lv_obj_remove_flag(message_area, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(message_area, LV_OPA_80, 0);
    } else {
        lv_obj_add_flag(message_area, LV_OBJ_FLAG_HIDDEN);
    }
}
