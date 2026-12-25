#include "ui_page_input.h"
#include "ui_app.h"
#include "ui_icon.h"
#include "pages/ui_home.h"

enum { SWIPE_MIN_DISTANCE = 42, SWIPE_EDGE_DIVISOR = 6 };

static lv_obj_t *pressed_page;
static lv_indev_t *pressed_input;
static lv_point_t start;
static lv_dir_t start_edges;
static lv_obj_t *swipe_hint;
static lv_dir_t hint_direction;

static void show_swipe_hint(lv_dir_t direction)
{
    if (direction == hint_direction) return;
    hint_direction = direction;
    if (direction == LV_DIR_NONE) {
        if (swipe_hint != NULL) lv_obj_add_flag(swipe_hint, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    UI_ICON_ID_T icon;
    lv_align_t align;
    int32_t x = 0;
    int32_t y = 0;
    switch (direction) {
        case LV_DIR_TOP:
            icon = UI_ICON_SWIPE_UP;
            align = LV_ALIGN_TOP_MID;
            y = 64;
            break;
        case LV_DIR_BOTTOM:
            icon = UI_ICON_SWIPE_DOWN;
            align = LV_ALIGN_BOTTOM_MID;
            y = -22;
            break;
        case LV_DIR_LEFT:
            icon = UI_ICON_SWIPE_LEFT;
            align = LV_ALIGN_LEFT_MID;
            x = 22;
            break;
        case LV_DIR_RIGHT:
            icon = UI_ICON_SWIPE_RIGHT;
            align = LV_ALIGN_RIGHT_MID;
            x = -22;
            break;
        default:
            return;
    }

    if (swipe_hint == NULL) swipe_hint = lv_label_create(lv_layer_top());
    if (swipe_hint == NULL) return;
    ui_icon_set(swipe_hint, icon);
    lv_obj_align(swipe_hint, align, x, y);
    lv_obj_move_foreground(swipe_hint);
    lv_obj_remove_flag(swipe_hint, LV_OBJ_FLAG_HIDDEN);
}

static void cancel_swipe(void)
{
    pressed_page = NULL;
    pressed_input = NULL;
    show_swipe_hint(LV_DIR_NONE);
}

static lv_dir_t swipe_direction(lv_point_t point)
{
    int32_t dx = point.x - start.x;
    int32_t dy = point.y - start.y;
    int32_t horizontal = LV_ABS(dx);
    int32_t vertical = LV_ABS(dy);
    if (vertical >= SWIPE_MIN_DISTANCE && horizontal * 4 <= vertical * 3) {
        return dy < 0 ? LV_DIR_TOP : LV_DIR_BOTTOM;
    }
    if (horizontal >= SWIPE_MIN_DISTANCE && vertical * 4 <= horizontal * 3) {
        return dx > 0 ? LV_DIR_RIGHT : LV_DIR_LEFT;
    }
    return LV_DIR_NONE;
}

static void settings_swipe(lv_event_t *event)
{
    lv_indev_t *input = lv_indev_active();
    lv_obj_t *object = lv_event_get_current_target(event);
    if (lv_event_get_target(event) != object) return;
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_DELETE || code == LV_EVENT_PRESS_LOST || code == LV_EVENT_INDEV_RESET) {
        if (pressed_page == object) cancel_swipe();
        return;
    }
    if (input == NULL || lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER) return;
    if (pressed_page != NULL && (pressed_page != object || pressed_input != input)) return;

    lv_point_t point;
    lv_indev_get_point(input, &point);
    lv_dir_t allowed = (lv_dir_t)(uintptr_t)lv_event_get_user_data(event);
    if (code == LV_EVENT_PRESSED) {
        cancel_swipe();
        UI_APP_PAGE_T page = ui_app_get_page();
        if (page == UI_APP_CONVERSATION) return;
        lv_display_t *display = lv_indev_get_display(input);
        int32_t width = lv_display_get_horizontal_resolution(display);
        int32_t height = lv_display_get_vertical_resolution(display);
        start_edges = LV_DIR_NONE;
        if (point.x < width / SWIPE_EDGE_DIVISOR) start_edges |= LV_DIR_RIGHT;
        if (point.x >= width - width / SWIPE_EDGE_DIVISOR) start_edges |= LV_DIR_LEFT;
        if (point.y < height / SWIPE_EDGE_DIVISOR) start_edges |= LV_DIR_BOTTOM;
        if (point.y >= height - height / SWIPE_EDGE_DIVISOR) start_edges |= LV_DIR_TOP;
        /* A top-edge press may be another face swipe. Keep the GIF until release. */
        if (page == UI_APP_HOME && !(start_edges & LV_DIR_BOTTOM) && ui_home_activity()) return;
        if (!(start_edges & allowed)) return;
        pressed_page = object;
        pressed_input = input;
        start = point;
    } else if (code == LV_EVENT_PRESSING) {
        show_swipe_hint(swipe_direction(point) & allowed & start_edges);
    } else if (code == LV_EVENT_RELEASED) {
        lv_dir_t direction = swipe_direction(point) & allowed & start_edges;
        cancel_swipe();
        if (ui_app_get_page() == UI_APP_HOME && (start_edges & LV_DIR_BOTTOM) &&
            direction != LV_DIR_BOTTOM && ui_home_activity()) return;
        if (direction != LV_DIR_NONE) ui_app_swipe(direction);
    }
}

void ui_page_add_settings_swipe(lv_obj_t *object, lv_dir_t direction)
{
    lv_obj_remove_flag(object, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(object, LV_OBJ_FLAG_PRESS_LOCK);
    void *arg = (void *)(uintptr_t)direction;
    lv_obj_add_event_cb(object, settings_swipe, LV_EVENT_PRESSED, arg);
    lv_obj_add_event_cb(object, settings_swipe, LV_EVENT_PRESSING, arg);
    lv_obj_add_event_cb(object, settings_swipe, LV_EVENT_RELEASED, arg);
    lv_obj_add_event_cb(object, settings_swipe, LV_EVENT_PRESS_LOST, arg);
    lv_obj_add_event_cb(object, settings_swipe, LV_EVENT_INDEV_RESET, arg);
    lv_obj_add_event_cb(object, settings_swipe, LV_EVENT_DELETE, arg);
}

void ui_page_input_reset_for_navigation(void)
{
    /* A held encoder key or finger must not activate the destination control. */
    for (lv_indev_t *input = lv_indev_get_next(NULL); input != NULL; input = lv_indev_get_next(input)) {
        lv_indev_reset(input, NULL);
        lv_indev_wait_release(input);
        /* Home has no group, and the old page may unload after the transition. */
        if (lv_indev_get_type(input) == LV_INDEV_TYPE_ENCODER) {
            lv_indev_set_group(input, NULL);
        }
    }
}

void ui_page_input_init(UI_PAGE_INPUT_T *input)
{
    input->group = lv_group_create();
    lv_group_set_wrap(input->group, true);
}

void ui_page_input_activate(UI_PAGE_INPUT_T *input, bool editing)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i != NULL; i = lv_indev_get_next(i)) {
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_ENCODER) {
            lv_indev_set_group(i, input->group);
            break;
        }
    }
    lv_group_set_editing(input->group, editing);
}

void ui_page_input_deactivate(UI_PAGE_INPUT_T *input)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i != NULL; i = lv_indev_get_next(i)) {
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_ENCODER && lv_indev_get_group(i) == input->group) {
            lv_indev_set_group(i, NULL);
        }
    }
}

void ui_page_input_destroy(UI_PAGE_INPUT_T *input)
{
    ui_page_input_deactivate(input);
    lv_group_delete(input->group);
    input->group = NULL;
}

lv_obj_t *ui_page_create_root(void)
{
    lv_obj_t *root = lv_obj_create(NULL);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, 360, 360);
    lv_obj_center(root);
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(root, lv_color_white(), 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    ui_page_add_settings_swipe(root, LV_DIR_RIGHT);
    return root;
}
