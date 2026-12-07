#include "ui_page_input.h"
#include "ui_app.h"
#include "pages/ui_home.h"

enum { SWIPE_MIN_DISTANCE = 36 };

static void settings_swipe(lv_event_t *event)
{
    static lv_obj_t *pressed_page;
    static lv_indev_t *pressed_input;
    static lv_point_t start;

    lv_indev_t *input = lv_indev_active();
    lv_obj_t *object = lv_event_get_current_target(event);
    if (lv_event_get_target(event) != object) return;
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_DELETE || code == LV_EVENT_PRESS_LOST) {
        if (pressed_page == object) pressed_page = NULL;
        return;
    }
    if (input == NULL || lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER) return;

    lv_dir_t allowed = (lv_dir_t)(uintptr_t)lv_event_get_user_data(event);
    lv_point_t point;
    lv_indev_get_point(input, &point);
    if (code == LV_EVENT_PRESSED) {
        bool dismiss_idle = ui_app_get_page() == UI_APP_HOME && ui_home_activity();
        pressed_page = dismiss_idle ? NULL : object;
        pressed_input = input;
        start = point;
    } else if (pressed_page == object && pressed_input == input) {
        pressed_page = NULL;
        int32_t dx = point.x - start.x;
        int32_t dy = point.y - start.y;
        lv_dir_t direction = LV_DIR_NONE;
        if (-dy >= SWIPE_MIN_DISTANCE && LV_ABS(dx) <= -dy) {
            direction = LV_DIR_TOP;
        } else if (dy >= SWIPE_MIN_DISTANCE && LV_ABS(dx) <= dy) {
            direction = LV_DIR_BOTTOM;
        } else if (LV_ABS(dx) >= SWIPE_MIN_DISTANCE && LV_ABS(dy) <= LV_ABS(dx)) {
            direction = dx > 0 ? LV_DIR_RIGHT : LV_DIR_LEFT;
        }
        if (direction & allowed) {
            ui_app_swipe(direction);
        }
    }
}

void ui_page_add_settings_swipe(lv_obj_t *object, lv_dir_t direction)
{
    lv_obj_remove_flag(object, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(object, LV_OBJ_FLAG_PRESS_LOCK);
    void *arg = (void *)(uintptr_t)direction;
    lv_obj_add_event_cb(object, settings_swipe, LV_EVENT_PRESSED, arg);
    lv_obj_add_event_cb(object, settings_swipe, LV_EVENT_RELEASED, arg);
    lv_obj_add_event_cb(object, settings_swipe, LV_EVENT_PRESS_LOST, arg);
    lv_obj_add_event_cb(object, settings_swipe, LV_EVENT_DELETE, arg);
}

void ui_page_input_init(UI_PAGE_INPUT_T *input)
{
    input->group = lv_group_create();
    lv_group_set_wrap(input->group, true);
}

void ui_page_input_activate(UI_PAGE_INPUT_T *input, bool editing)
{
    if (input->encoder == NULL || lv_indev_get_group(input->encoder) != input->group) {
        for (lv_indev_t *i = lv_indev_get_next(NULL); i != NULL; i = lv_indev_get_next(i)) {
            if (lv_indev_get_type(i) == LV_INDEV_TYPE_ENCODER) {
                input->encoder = i;
                input->previous = lv_indev_get_group(i);
                lv_indev_set_group(i, input->group);
                break;
            }
        }
    }
    lv_group_set_editing(input->group, editing);
}

void ui_page_input_deactivate(UI_PAGE_INPUT_T *input)
{
    if (input->encoder != NULL && lv_indev_get_group(input->encoder) == input->group) {
        lv_indev_set_group(input->encoder, input->previous);
    }
    input->encoder = NULL;
    input->previous = NULL;
}

void ui_page_input_destroy(UI_PAGE_INPUT_T *input)
{
    ui_page_input_deactivate(input);
    lv_group_delete(input->group);
    input->group = NULL;
}

lv_obj_t *ui_page_create_root(void)
{
    lv_obj_t *root = lv_obj_create(lv_screen_active());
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
