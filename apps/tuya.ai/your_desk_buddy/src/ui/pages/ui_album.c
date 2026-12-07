#include "ui_album.h"
#include "ui_app.h"
#include "components/ui_page_input.h"
#include "components/ui_status_bar.h"
#include "components/ui_icon.h"
#include "ai_picture.h"
#include "ai_picture_input.h"
#include "image_album_thumb.h"
#include "lv_vendor.h"
#include "tal_api.h"
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

LV_FONT_DECLARE(ui_font_vision_16);

enum {
    FRAME_WIDTH = 248,
    FRAME_HEIGHT = 160,
    FRAME_RADIUS = 14,
};

static lv_obj_t *root;
static lv_obj_t *title;
static lv_obj_t *image;
static lv_obj_t *frame;
static lv_obj_t *back_button;
static lv_obj_t *empty_state;
static lv_obj_t *previous;
static lv_obj_t *next;
static lv_obj_t *ai_button;
static lv_obj_t *delete_button;
static lv_obj_t *hint;
static lv_obj_t *confirm_layer;
static lv_obj_t *confirm_close;
static lv_obj_t *ai_layer;
static lv_obj_t *ai_status;
static lv_obj_t *ai_close;
static UI_PAGE_INPUT_T input;
static ALBUM_THUMB_T displayed;
static lv_image_dsc_t descriptor;
static atomic_uint revision;
static atomic_uint requested_index;
static atomic_bool visible;
static atomic_bool online;
static atomic_bool ai_requested;
static atomic_uint hint_deadline;
static unsigned current_index;
static unsigned total;
static bool confirm_open;
static bool ai_open;
static char current_name[ALBUM_FILENAME_MAX_LEN];
static lv_obj_t *pressed_arrow;
static lv_indev_t *pressed_arrow_input;
static lv_point_t pressed_arrow_point;
static lv_indev_t *photo_input;
static lv_point_t photo_start;

static void set_hint(const char *text)
{
    lv_label_set_text_static(hint, text == NULL || text[0] == '\0' ? "滑动切换" : text);
}

static void show_temporary_hint(const char *text)
{
    set_hint(text);
    atomic_store(&hint_deadline, (uint32_t)tal_system_get_millisecond() + 2000U);
}

static void clear_image(void)
{
    lv_image_set_src(image, NULL);
    lv_obj_add_flag(image, LV_OBJ_FLAG_HIDDEN);
    album_thumb_free(&displayed);
}

static void update_controls(void)
{
    bool has_image = total != 0U;
    if (has_image) lv_label_set_text_fmt(title, "相册 %u / %u", current_index + 1U, total);
    else lv_label_set_text_static(title, "相册");
    if (has_image) {
        lv_obj_remove_flag(title, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(back_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(empty_state, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(previous, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(next, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(ai_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(delete_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(hint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(frame, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(title, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(back_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(empty_state, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(previous, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(next, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ai_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(delete_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(hint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(frame, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_opa(previous, current_index > 0 ? LV_OPA_COVER : LV_OPA_30, 0);
    lv_obj_set_style_opa(next, current_index + 1U < total ? LV_OPA_COVER : LV_OPA_30, 0);
}

static void turn_page(bool forward)
{
    if (confirm_open || ai_open) return;
    unsigned index = atomic_load(&requested_index);
    if (total == 0U) return;
    if (forward && index + 1U < total) {
        ++index;
    } else if (!forward && index > 0U) {
        --index;
    } else {
        show_temporary_hint(forward ? "已经是最后一张" : "已经是第一张");
        return;
    }
    PR_NOTICE("[ALBUM] page %u/%u", index + 1U, total);
    atomic_store(&requested_index, index);
    atomic_fetch_add(&revision, 1);
}

static void arrow_event(lv_event_t *event)
{
    lv_obj_t *button = lv_event_get_current_target(event);
    if (button != previous && button != next) return;

    lv_event_code_t code = lv_event_get_code(event);
    lv_indev_t *indev = lv_indev_active();
    if (code == LV_EVENT_PRESSED) {
        pressed_arrow = button;
        pressed_arrow_input = indev;
        if (indev != NULL && lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
            lv_indev_get_point(indev, &pressed_arrow_point);
        }
    } else if (code == LV_EVENT_PRESS_LOST) {
        if (pressed_arrow == button) pressed_arrow = NULL;
    } else if (code == LV_EVENT_RELEASED && pressed_arrow == button && pressed_arrow_input == indev) {
        pressed_arrow = NULL;
        if (indev != NULL && lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
            lv_point_t point;
            lv_indev_get_point(indev, &point);
            if (LV_ABS(point.x - pressed_arrow_point.x) > 24 ||
                LV_ABS(point.y - pressed_arrow_point.y) > 24) return;
        }
        turn_page(button == next);
    }
}

static void photo_swipe_event(lv_event_t *event)
{
    if (confirm_open || ai_open) return;
    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) return;
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        photo_input = indev;
        lv_indev_get_point(indev, &photo_start);
    } else if (code == LV_EVENT_PRESS_LOST) {
        photo_input = NULL;
    } else if (code == LV_EVENT_RELEASED && photo_input == indev) {
        photo_input = NULL;
        lv_point_t point;
        lv_indev_get_point(indev, &point);
        int32_t dx = point.x - photo_start.x;
        int32_t dy = point.y - photo_start.y;
        if (LV_ABS(dx) >= 36 && LV_ABS(dx) > LV_ABS(dy)) turn_page(dx < 0);
    }
}

static lv_obj_t *make_pill(lv_obj_t *parent, int width, int height, const char *text)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button, width, height);
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x0F766E), LV_STATE_FOCUSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_set_ext_click_area(button, 6);
    lv_obj_t *label = lv_label_create(button);
    if (strcmp(text, LV_SYMBOL_LEFT) != 0 && strcmp(text, LV_SYMBOL_RIGHT) != 0) {
        lv_obj_set_style_text_font(label, &ui_font_vision_16, 0);
    }
    lv_label_set_text_static(label, text);
    lv_obj_center(label);
    return button;
}

static lv_obj_t *create_arrow(const char *symbol)
{
    lv_obj_t *button = make_pill(root, 44, 44, symbol);
    lv_obj_set_style_bg_opa(button, LV_OPA_70, 0);
    lv_obj_add_event_cb(button, arrow_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(button, arrow_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(button, arrow_event, LV_EVENT_PRESS_LOST, NULL);
    lv_group_add_obj(input.group, button);
    return button;
}

static void back_clicked(lv_event_t *event)
{
    (void)event;
    ui_app_show_page(UI_APP_TAKEPHOTO);
}

static void empty_take_photo(lv_event_t *event)
{
    (void)event;
    ui_app_show_page(UI_APP_TAKEPHOTO);
}

static void close_ai_modal(void)
{
    ai_open = false;
    lv_obj_add_flag(ai_layer, LV_OBJ_FLAG_HIDDEN);
    if (total != 0U) lv_group_focus_obj(ai_button);
}

static void ai_close_clicked(lv_event_t *event)
{
    (void)event;
    close_ai_modal();
}

static void show_ai_modal(const char *text)
{
    ai_open = true;
    lv_label_set_text_static(ai_status, text);
    lv_obj_remove_flag(ai_layer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(ai_layer);
    lv_group_focus_obj(ai_close);
}

static void ai_clicked(lv_event_t *event)
{
    (void)event;
    if (total == 0U || current_name[0] == '\0') return;
    lv_obj_remove_state(ai_button, LV_STATE_FOCUSED | LV_STATE_FOCUS_KEY);
    if (!atomic_load(&online)) {
        show_ai_modal("设备未联网");
        return;
    }
    atomic_store(&ai_requested, true);
    show_ai_modal("正在识图...");
}

static void close_confirm(void)
{
    confirm_open = false;
    lv_obj_add_flag(confirm_layer, LV_OBJ_FLAG_HIDDEN);
    if (total != 0U) lv_group_focus_obj(delete_button);
}

static void confirm_close_clicked(lv_event_t *event)
{
    (void)event;
    close_confirm();
}

static void delete_clicked(lv_event_t *event)
{
    (void)event;
    if (total == 0U || current_name[0] == '\0') return;
    if (ai_open) close_ai_modal();
    confirm_open = true;
    lv_obj_remove_flag(confirm_layer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(confirm_layer);
    lv_group_focus_obj(confirm_close);
}

static void confirm_delete_clicked(lv_event_t *event)
{
    (void)event;
    if (current_name[0] != '\0') {
        IMAGE_ALBUM_HANDLE album = image_album_find_by_name(ai_picture_get_album_name());
        OPERATE_RET rt = image_album_delete(album, current_name);
        PR_NOTICE("[ALBUM] delete %s: %d", current_name, rt);
        (void)ai_picture_input_del_from_album(current_name);
        if (rt == OPRT_OK) current_name[0] = '\0';
    }
    close_confirm();
    atomic_store(&requested_index, current_index);
    atomic_fetch_add(&revision, 1);
}

void ui_album_set_online(bool connected)
{
    atomic_store(&online, connected);
}

void ui_album_show(void)
{
    if (root == NULL) {
        root = ui_page_create_root();
        ui_page_input_init(&input);

        back_button = make_pill(root, 40, 40, LV_SYMBOL_LEFT);
        lv_obj_align(back_button, LV_ALIGN_TOP_LEFT, 52, 52);
        lv_obj_add_event_cb(back_button, back_clicked, LV_EVENT_CLICKED, NULL);
        lv_group_add_obj(input.group, back_button);

        title = lv_label_create(root);
        lv_obj_set_style_text_font(title, &ui_font_vision_16, 0);
        lv_label_set_text_static(title, "相册");
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 57);

        frame = lv_obj_create(root);
        lv_obj_remove_style_all(frame);
        lv_obj_set_size(frame, FRAME_WIDTH, FRAME_HEIGHT);
        lv_obj_align(frame, LV_ALIGN_CENTER, 0, 10);
        lv_obj_set_style_radius(frame, 0, 0);
        lv_obj_set_style_clip_corner(frame, false, 0);
        lv_obj_set_style_bg_color(frame, lv_color_hex(0x0F172A), 0);
        lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
        lv_obj_remove_flag(frame, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_add_flag(frame, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_add_event_cb(frame, photo_swipe_event, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(frame, photo_swipe_event, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(frame, photo_swipe_event, LV_EVENT_PRESS_LOST, NULL);

        image = lv_image_create(frame);
        lv_obj_set_size(image, FRAME_WIDTH, FRAME_HEIGHT);
        lv_image_set_inner_align(image, LV_IMAGE_ALIGN_STRETCH);
        lv_obj_center(image);
        lv_obj_add_flag(image, LV_OBJ_FLAG_HIDDEN);

        previous = create_arrow(LV_SYMBOL_LEFT);
        next = create_arrow(LV_SYMBOL_RIGHT);
        lv_obj_align(previous, LV_ALIGN_LEFT_MID, 12, 10);
        lv_obj_align(next, LV_ALIGN_RIGHT_MID, -12, 10);

        ai_button = make_pill(root, 58, 30, "AI");
        lv_obj_align(ai_button, LV_ALIGN_BOTTOM_MID, -34, -46);
        lv_obj_add_event_cb(ai_button, ai_clicked, LV_EVENT_CLICKED, NULL);
        lv_group_add_obj(input.group, ai_button);

        delete_button = make_pill(root, 58, 30, "删除");
        lv_obj_align(delete_button, LV_ALIGN_BOTTOM_MID, 34, -46);
        lv_obj_add_event_cb(delete_button, delete_clicked, LV_EVENT_CLICKED, NULL);
        lv_group_add_obj(input.group, delete_button);

        hint = lv_label_create(root);
        lv_obj_set_style_text_font(hint, &ui_font_vision_16, 0);
        lv_obj_set_style_text_color(hint, lv_color_hex(0x94A3B8), 0);
        lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -18);
        set_hint(NULL);

        empty_state = lv_obj_create(root);
        lv_obj_remove_style_all(empty_state);
        lv_obj_set_size(empty_state, 250, 210);
        lv_obj_align(empty_state, LV_ALIGN_CENTER, 0, 24);
        lv_obj_remove_flag(empty_state, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *empty_icon = lv_obj_create(empty_state);
        lv_obj_remove_style_all(empty_icon);
        lv_obj_set_size(empty_icon, 78, 58);
        lv_obj_align(empty_icon, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_set_style_border_width(empty_icon, 0, 0);
        lv_obj_set_style_radius(empty_icon, 8, 0);
        lv_obj_set_style_bg_opa(empty_icon, LV_OPA_TRANSP, 0);
        lv_obj_remove_flag(empty_icon, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        static const lv_point_precise_t dash_top[] = {{1, 1}, {77, 1}};
        static const lv_point_precise_t dash_bottom[] = {{1, 57}, {77, 57}};
        static const lv_point_precise_t dash_left[] = {{1, 1}, {1, 57}};
        static const lv_point_precise_t dash_right[] = {{77, 1}, {77, 57}};
        const lv_point_precise_t *dashes[] = {dash_top, dash_bottom, dash_left, dash_right};
        for (unsigned i = 0; i < sizeof(dashes) / sizeof(dashes[0]); ++i) {
            lv_obj_t *dash = lv_line_create(empty_icon);
            lv_line_set_points(dash, dashes[i], 2);
            lv_obj_set_style_line_width(dash, 2, 0);
            lv_obj_set_style_line_color(dash, lv_color_hex(0xAAB4C0), 0);
            lv_obj_set_style_line_dash_width(dash, 5, 0);
            lv_obj_set_style_line_dash_gap(dash, 4, 0);
        }
        static const lv_point_precise_t mountain_points[] = {{8, 43}, {26, 22}, {40, 35}, {51, 25}, {69, 43}};
        lv_obj_t *mountain = lv_line_create(empty_icon);
        lv_line_set_points(mountain, mountain_points, sizeof(mountain_points) / sizeof(mountain_points[0]));
        lv_obj_set_style_line_width(mountain, 2, 0);
        lv_obj_set_style_line_color(mountain, lv_color_hex(0xE2E8F0), 0);
        lv_obj_set_style_line_rounded(mountain, true, 0);
        lv_obj_t *sun = lv_obj_create(empty_icon);
        lv_obj_remove_style_all(sun);
        lv_obj_set_size(sun, 6, 6);
        lv_obj_set_pos(sun, 56, 11);
        lv_obj_set_style_radius(sun, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(sun, lv_color_hex(0xE2E8F0), 0);
        lv_obj_set_style_bg_opa(sun, LV_OPA_COVER, 0);
        lv_obj_t *empty_label = lv_label_create(empty_state);
        lv_obj_set_style_text_font(empty_label, &ui_font_vision_16, 0);
        lv_label_set_text_static(empty_label, "相册空空");
        lv_obj_align(empty_label, LV_ALIGN_TOP_MID, 0, 72);
        lv_obj_t *take = make_pill(empty_state, 92, 34, "去拍一张");
        lv_obj_set_style_bg_color(take, lv_color_hex(0x10B981), 0);
        lv_obj_set_style_bg_color(take, lv_color_hex(0x10B981), LV_STATE_FOCUSED);
        lv_obj_align(take, LV_ALIGN_TOP_MID, 0, 106);
        lv_obj_add_event_cb(take, empty_take_photo, LV_EVENT_CLICKED, NULL);
        lv_group_add_obj(input.group, take);
        lv_obj_t *empty_hint = lv_label_create(empty_state);
        lv_obj_set_style_text_font(empty_hint, &ui_font_vision_16, 0);
        lv_obj_set_style_text_color(empty_hint, lv_color_hex(0x64748B), 0);
        lv_label_set_text_static(empty_hint, "你拍的照片会自动保存在这里");
        lv_obj_align(empty_hint, LV_ALIGN_TOP_MID, 0, 158);

        confirm_layer = lv_obj_create(root);
        lv_obj_remove_style_all(confirm_layer);
        lv_obj_set_size(confirm_layer, 276, 204);
        lv_obj_center(confirm_layer);
        lv_obj_set_style_radius(confirm_layer, 24, 0);
        lv_obj_set_style_bg_color(confirm_layer, lv_color_hex(0x0F172A), 0);
        lv_obj_set_style_bg_opa(confirm_layer, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(confirm_layer, 1, 0);
        lv_obj_set_style_border_color(confirm_layer, lv_color_hex(0x334155), 0);
        lv_obj_remove_flag(confirm_layer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(confirm_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *confirm_title = lv_label_create(confirm_layer);
        lv_obj_set_style_text_font(confirm_title, &ui_font_vision_16, 0);
        lv_label_set_text_static(confirm_title, "删除这张照片？");
        lv_obj_align(confirm_title, LV_ALIGN_TOP_MID, 0, 32);
        confirm_close = make_pill(confirm_layer, 96, 36, "关闭");
        lv_obj_align(confirm_close, LV_ALIGN_BOTTOM_MID, -54, -22);
        lv_obj_add_event_cb(confirm_close, confirm_close_clicked, LV_EVENT_CLICKED, NULL);
        lv_group_add_obj(input.group, confirm_close);
        lv_obj_t *confirm_delete = make_pill(confirm_layer, 96, 36, "确认删除");
        lv_obj_align(confirm_delete, LV_ALIGN_BOTTOM_MID, 54, -22);
        lv_obj_add_event_cb(confirm_delete, confirm_delete_clicked, LV_EVENT_CLICKED, NULL);
        lv_group_add_obj(input.group, confirm_delete);

        ai_layer = lv_obj_create(root);
        lv_obj_remove_style_all(ai_layer);
        lv_obj_set_size(ai_layer, 276, 204);
        lv_obj_center(ai_layer);
        lv_obj_set_style_radius(ai_layer, 24, 0);
        lv_obj_set_style_bg_color(ai_layer, lv_color_hex(0x0F172A), 0);
        lv_obj_set_style_bg_opa(ai_layer, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(ai_layer, 1, 0);
        lv_obj_set_style_border_color(ai_layer, lv_color_hex(0x334155), 0);
        lv_obj_remove_flag(ai_layer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(ai_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *ai_title = lv_label_create(ai_layer);
        lv_obj_set_style_text_font(ai_title, &ui_font_vision_16, 0);
        lv_label_set_text_static(ai_title, "AI 识图");
        lv_obj_align(ai_title, LV_ALIGN_TOP_MID, 0, 28);
        ai_status = lv_label_create(ai_layer);
        lv_obj_set_width(ai_status, 270);
        lv_obj_set_style_text_font(ai_status, &ui_font_vision_16, 0);
        lv_obj_set_style_text_align(ai_status, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text_static(ai_status, "");
        lv_obj_align(ai_status, LV_ALIGN_CENTER, 0, -10);
        ai_close = make_pill(ai_layer, 96, 36, "关闭");
        lv_obj_align(ai_close, LV_ALIGN_BOTTOM_MID, 0, -22);
        lv_obj_add_event_cb(ai_close, ai_close_clicked, LV_EVENT_CLICKED, NULL);
        lv_group_add_obj(input.group, ai_close);
    }

    confirm_open = false;
    ai_open = false;
    lv_obj_add_flag(confirm_layer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ai_layer, LV_OBJ_FLAG_HIDDEN);
    clear_image();
    current_name[0] = '\0';
    current_index = total = 0;
    set_hint(NULL);
    update_controls();
    lv_obj_remove_flag(root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(root);
    ui_page_input_activate(&input, false);
    ui_status_bar_show();
    atomic_store(&requested_index, 0);
    atomic_store(&visible, true);
    atomic_fetch_add(&revision, 1);
}

void ui_album_hide(void)
{
    if (root == NULL || !atomic_exchange(&visible, false)) return;
    confirm_open = false;
    ai_open = false;
    atomic_store(&ai_requested, false);
    atomic_fetch_add(&revision, 1);
    clear_image();
    lv_obj_add_flag(ai_layer, LV_OBJ_FLAG_HIDDEN);
    ui_page_input_deactivate(&input);
    lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
    ui_status_bar_hide();
}

void ui_album_poll(void)
{
    uint32_t deadline = atomic_load(&hint_deadline);
    if (deadline != 0U && (int32_t)((uint32_t)tal_system_get_millisecond() - deadline) >= 0) {
        atomic_store(&hint_deadline, 0U);
        lv_vendor_disp_lock();
        if (total != 0U) set_hint(NULL);
        lv_vendor_disp_unlock();
    }

    if (atomic_exchange(&ai_requested, false)) {
        OPERATE_RET rt = OPRT_RESOURCE_NOT_READY;
        if (current_name[0] != '\0' && atomic_load(&online)) {
            IMAGE_ALBUM_HANDLE album = image_album_find_by_name(ai_picture_get_album_name());
            uint8_t *data = NULL;
            size_t size = 0U;
            rt = image_album_read(album, current_name, AI_PICTURE_GET_STORAGE_TP, &data, &size);
            if (rt == OPRT_OK) {
                rt = ai_picture_input_recognize(data, (uint32_t)size);
                image_album_free_file_data(data);
            }
        }
        lv_vendor_disp_lock();
        lv_label_set_text_static(ai_status, rt == OPRT_OK ? "已发送，请听回复" : "识图失败");
        lv_obj_remove_state(ai_button, LV_STATE_FOCUSED | LV_STATE_FOCUS_KEY);
        lv_vendor_disp_unlock();
        lv_vendor_wake();
    }

    static unsigned processed;
    unsigned request = atomic_load(&revision);
    if (!atomic_load(&visible) || request == processed) return;
    processed = request;
    unsigned index = atomic_load(&requested_index);
    unsigned count = 0U;
    ALBUM_THUMB_T thumbnail = {0};
    char next_name[ALBUM_FILENAME_MAX_LEN] = {0};
    IMAGE_ALBUM_SCAN_HANDLE scan = NULL;
    OPERATE_RET rt = image_album_scan_init(ai_picture_get_album_name(), AI_PICTURE_GET_STORAGE_TP, &scan);
    if (rt == OPRT_OK) {
        const IMAGE_ALBUM_SORT_OPT_T sort = {IMAGE_ALBUM_SORT_SAVE_SEQ, IMAGE_ALBUM_SORT_DESC};
        count = image_album_scan_get_count(scan);
        if (count != 0U) {
            if (index >= count) index = count - 1U;
            ALBUM_IMAGE_ITEM_T item;
            rt = image_album_scan_set_sort(scan, &sort);
            if (rt == OPRT_OK && index > 0U) rt = image_album_scan_seek(scan, index);
            if (rt == OPRT_OK) rt = image_album_scan_next(scan, &item);
            if (rt == OPRT_OK) {
                strncpy(next_name, item.filename, sizeof(next_name) - 1U);
                const ALBUM_THUMB_CFG_T cfg = {
                    FRAME_WIDTH, FRAME_HEIGHT, ALBUM_THUMB_FMT_RGB565, ALBUM_THUMB_FIT_COVER,
                };
                rt = album_thumb_get(image_album_find_by_name(ai_picture_get_album_name()), item.filename,
                                     AI_PICTURE_GET_STORAGE_TP, &cfg, &thumbnail);
            }
        }
        image_album_scan_deinit(scan);
    }

    lv_vendor_disp_lock();
    if (atomic_load(&visible) && request == atomic_load(&revision)) {
        clear_image();
        current_index = index;
        total = count;
        atomic_store(&requested_index, index);
        if (rt == OPRT_OK && thumbnail.buf != NULL) {
            strncpy(current_name, next_name, sizeof(current_name) - 1U);
            displayed = thumbnail;
            thumbnail.buf = NULL;
            descriptor = (lv_image_dsc_t){
                .header.magic = LV_IMAGE_HEADER_MAGIC,
                .header.cf = LV_COLOR_FORMAT_RGB565,
                .header.w = displayed.width,
                .header.h = displayed.height,
                .header.stride = displayed.width * 2U,
                .data = displayed.buf,
                .data_size = displayed.size,
            };
            lv_image_set_src(image, &descriptor);
            lv_obj_set_size(image, FRAME_WIDTH, FRAME_HEIGHT);
            lv_image_set_inner_align(image, LV_IMAGE_ALIGN_STRETCH);
            lv_obj_center(image);
            lv_obj_remove_flag(image, LV_OBJ_FLAG_HIDDEN);
        } else {
            current_name[0] = '\0';
        }
        update_controls();
    }
    lv_vendor_disp_unlock();
    album_thumb_free(&thumbnail);
    lv_vendor_wake();
}
