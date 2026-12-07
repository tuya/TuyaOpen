/** @brief Settings menu for the 360x360 round panel. */
#include "ui_settings.h"
#include "components/ui_status_bar.h"
#include "components/ui_icon.h"
#include "components/ui_page_input.h"
#include "tal_api.h"

static lv_obj_t *root;
#if UI_SETTINGS_LAYOUT == UI_SETTINGS_LAYOUT_RING
static lv_obj_t *selection_label;
enum { RING_RADIUS = 122, RING_STEP = 360 / UI_SETTINGS_COUNT };
#if UI_SETTINGS_RING_ANIMATION
enum { RING_ROTATE_MS = 340 };
static lv_obj_t *ring_buttons[UI_SETTINGS_COUNT];
static int32_t ring_angle;
#endif
#elif UI_SETTINGS_LAYOUT == UI_SETTINGS_LAYOUT_SCROLL
#if UI_SETTINGS_ROLLER_ROWS != 3 && UI_SETTINGS_ROLLER_ROWS != 5
#error "UI_SETTINGS_ROLLER_ROWS must be 3 or 5"
#endif
static bool roller_center_tap;
static uint32_t roller_pressed_selection;
#else
#error "Unsupported UI_SETTINGS_LAYOUT"
#endif
static lv_group_t *group;
static lv_group_t *previous_group;
static lv_indev_t *encoder;
static UI_SETTINGS_ACTION_CB action_cb;
static const char *const names[UI_SETTINGS_COUNT] = {
    "返回主页",
    "拍照",
    "声音", "亮度", "网络", "OTA",
};
static const UI_ICON_ID_T icons[UI_SETTINGS_COUNT] = {
    UI_ICON_BACK,
    UI_ICON_CAMERA,
    UI_ICON_VOLUME_MENU,
    UI_ICON_BRIGHTNESS_MENU, UI_ICON_WIFI_MENU, UI_ICON_OTA_MENU,
};

static void restore_encoder(void)
{
    if (encoder != NULL && lv_indev_get_group(encoder) == group) {
        lv_indev_set_group(encoder, previous_group);
    }
    encoder = NULL;
    previous_group = NULL;
}

static void bind_encoder(void)
{
    if (encoder != NULL && lv_indev_get_group(encoder) == group) return;
    for (lv_indev_t *input = lv_indev_get_next(NULL); input != NULL; input = lv_indev_get_next(input)) {
        if (lv_indev_get_type(input) == LV_INDEV_TYPE_ENCODER) {
            encoder = input;
            previous_group = lv_indev_get_group(input);
            lv_indev_set_group(input, group);
            break;
        }
    }
    lv_group_set_editing(group, UI_SETTINGS_LAYOUT == UI_SETTINGS_LAYOUT_SCROLL);
}

static void page_deleted(lv_event_t *event)
{
    (void)event;
#if UI_SETTINGS_LAYOUT == UI_SETTINGS_LAYOUT_RING && UI_SETTINGS_RING_ANIMATION
    lv_anim_delete(root, NULL);
#endif
    restore_encoder();
    lv_group_delete(group);
    group = NULL;
    root = NULL;
#if UI_SETTINGS_LAYOUT == UI_SETTINGS_LAYOUT_RING
    selection_label = NULL;
#endif
}

static void activate_option(uint32_t action)
{
    if (action >= UI_SETTINGS_COUNT) return;
    PR_NOTICE("[SETTINGS] clicked %s", names[action]);
    if (action_cb != NULL) action_cb((UI_SETTINGS_ACTION_T)action);
}

#if UI_SETTINGS_LAYOUT == UI_SETTINGS_LAYOUT_RING
#if UI_SETTINGS_RING_ANIMATION
static void position_ring(void *object, int32_t angle)
{
    (void)object;
    ring_angle = angle % 360;
    for (unsigned i = 0; i < UI_SETTINGS_COUNT; ++i) {
        int16_t bearing = (int16_t)((int32_t)i * RING_STEP + ring_angle);
        int32_t x = RING_RADIUS * lv_trigo_sin(bearing) / (1 << LV_TRIGO_SHIFT);
        int32_t y = -RING_RADIUS * lv_trigo_cos(bearing) / (1 << LV_TRIGO_SHIFT);
        lv_obj_align(ring_buttons[i], LV_ALIGN_CENTER, x, y);
    }
}

static void rotate_ring(UI_SETTINGS_ACTION_T action)
{
    int32_t target = -(int32_t)action * RING_STEP;
    int32_t delta = ((target - ring_angle) % 360 + 540) % 360 - 180;
    lv_anim_delete(root, position_ring);
    if (delta == 0) return;

    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, root);
    lv_anim_set_exec_cb(&animation, position_ring);
    lv_anim_set_values(&animation, ring_angle, ring_angle + delta);
    lv_anim_set_duration(&animation, RING_ROTATE_MS);
    lv_anim_set_path_cb(&animation, lv_anim_path_linear);
    lv_anim_start(&animation);
}
#endif

static void button_event(lv_event_t *event)
{
    lv_obj_t *button = lv_event_get_current_target(event);
    UI_SETTINGS_ACTION_T action = (UI_SETTINGS_ACTION_T)(uintptr_t)lv_obj_get_user_data(button);
    if (action >= UI_SETTINGS_COUNT) return;
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_FOCUSED) {
        lv_label_set_text_static(selection_label, names[action]);
#if UI_SETTINGS_RING_ANIMATION
        rotate_ring(action);
#endif
    } else if (code == LV_EVENT_CLICKED) {
        lv_group_focus_obj(button);
        activate_option(action);
    }
}

static void create_ring(void)
{
    lv_obj_t *orbit = lv_obj_create(root);
    lv_obj_remove_style_all(orbit);
    lv_obj_set_size(orbit, 246, 246);
    lv_obj_center(orbit);
    lv_obj_set_style_radius(orbit, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(orbit, lv_color_hex(0x334155), 0);
    lv_obj_set_style_border_width(orbit, 2, 0);
    lv_obj_remove_flag(orbit, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *center = lv_obj_create(root);
    lv_obj_remove_style_all(center);
    lv_obj_set_size(center, 142, 142);
    lv_obj_center(center);
    lv_obj_set_style_radius(center, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(center, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(center, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(center, lv_color_hex(0x334155), 0);
    lv_obj_set_style_border_width(center, 1, 0);
    lv_obj_remove_flag(center, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    selection_label = lv_label_create(center);
    lv_obj_set_style_text_font(selection_label, &ui_font_zh_26, 0);
    lv_label_set_text_static(selection_label, names[UI_SETTINGS_BACK]);
    lv_obj_center(selection_label);

#if UI_SETTINGS_RING_ANIMATION
    lv_obj_t *marker = lv_obj_create(root);
    lv_obj_remove_style_all(marker);
    lv_obj_set_size(marker, 72, 72);
    lv_obj_align(marker, LV_ALIGN_CENTER, 0, -RING_RADIUS);
    lv_obj_set_style_radius(marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(marker, lv_color_hex(0x134E4A), 0);
    lv_obj_set_style_bg_opa(marker, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(marker, lv_color_hex(0x5EEAD4), 0);
    lv_obj_set_style_border_width(marker, 2, 0);
    lv_obj_remove_flag(marker, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
#endif

    for (unsigned i = 0U; i < UI_SETTINGS_COUNT; ++i) {
        lv_obj_t *button = lv_button_create(root);
#if UI_SETTINGS_RING_ANIMATION
        ring_buttons[i] = button;
#endif
        lv_obj_remove_style_all(button);
        lv_obj_set_size(button, 62, 62);
        lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
        lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
        lv_obj_add_flag(button, LV_OBJ_FLAG_ADV_HITTEST);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(0x111827), 0);
        lv_obj_set_style_border_width(button, 2, 0);
        lv_obj_set_style_border_color(button, lv_color_hex(0x334155), 0);
#if !UI_SETTINGS_RING_ANIMATION
        int16_t bearing = (int16_t)(i * RING_STEP);
        int32_t x = RING_RADIUS * lv_trigo_sin(bearing) / (1 << LV_TRIGO_SHIFT);
        int32_t y = -RING_RADIUS * lv_trigo_cos(bearing) / (1 << LV_TRIGO_SHIFT);
        lv_obj_align(button, LV_ALIGN_CENTER, x, y);
        lv_obj_set_style_bg_color(button, lv_color_hex(0x134E4A), LV_STATE_FOCUSED);
        lv_obj_set_style_border_color(button, lv_color_hex(0x5EEAD4), LV_STATE_FOCUSED);
#endif
        lv_obj_set_style_bg_color(button, lv_color_hex(0x115E59), LV_STATE_PRESSED);
        lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_user_data(button, (void *)(uintptr_t)i);

        lv_obj_t *icon = ui_icon_create(button, icons[i]);
        lv_obj_center(icon);
        lv_obj_add_event_cb(button, button_event, LV_EVENT_FOCUSED, NULL);
        lv_obj_add_event_cb(button, button_event, LV_EVENT_CLICKED, NULL);
#if !UI_SETTINGS_RING_ANIMATION
        lv_group_add_obj(group, button);
#endif
    }
#if UI_SETTINGS_RING_ANIMATION
    position_ring(root, 0);
    for (unsigned i = 0; i < UI_SETTINGS_COUNT; ++i) lv_group_add_obj(group, ring_buttons[i]);
#endif
}
#else
static void draw_roller_card(lv_layer_t *layer, int32_t x, int32_t y, int32_t distance, unsigned option)
{
    bool selected = distance == 0;
    int32_t width = selected ? 212 : distance == 1 ? 170 : 146;
    int32_t height = selected ? 50 : 38;
    lv_area_t card = {x - width / 2, y - height / 2, x + width / 2 - 1, y + height / 2 - 1};

    lv_draw_rect_dsc_t background;
    lv_draw_rect_dsc_init(&background);
    background.bg_color = lv_color_hex(selected ? 0x134E4A : 0x111827);
    background.border_color = lv_color_hex(selected ? 0x5EEAD4 : 0x334155);
    background.border_width = selected ? 2 : 1;
    background.radius = selected ? 16 : 12;
    lv_draw_rect(layer, &background, &card);

    const UI_ICON_GLYPH_T *icon = &ui_icon_glyphs[icons[option]];
    const char *name = names[option];
    const lv_font_t *font = selected ? &ui_font_zh_32 : &ui_font_zh_20;
    int32_t icon_width = lv_text_get_width(icon->text, lv_strlen(icon->text), icon->font, 0);
    int32_t name_width = lv_text_get_width(name, lv_strlen(name), font, 0);
    int32_t gap = selected ? 12 : 8;
    int32_t left = x - (icon_width + gap + name_width) / 2;
    int32_t top = y - icon->font->line_height / 2;
    lv_area_t icon_area = {left, top, left + icon_width - 1, top + icon->font->line_height - 1};
    lv_draw_label_dsc_t text;
    lv_draw_label_dsc_init(&text);
    text.font = icon->font;
    text.color = lv_color_hex(selected ? 0x5EEAD4 : 0x94A3B8);
    text.text = icon->text;
    lv_draw_label(layer, &text, &icon_area);

    left += icon_width + gap;
    top = y - font->line_height / 2;
    lv_area_t name_area = {left, top, left + name_width - 1, top + font->line_height - 1};
    text.font = font;
    text.color = selected ? lv_color_white() : lv_color_hex(0xCBD5E1);
    text.text = name;
    lv_draw_label(layer, &text, &name_area);
}

static void draw_roller(lv_event_t *event)
{
    lv_obj_t *roller = lv_event_get_current_target(event);
    lv_obj_t *options_label = lv_obj_get_child(roller, 0);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_area_t options;
    lv_obj_get_coords(roller, &bounds);
    lv_obj_get_coords(options_label, &options);
    lv_area_t saved_clip = layer->_clip_area;
    lv_area_t clip;
    if (!_lv_area_intersect(&clip, &bounds, &saved_clip)) return;
    layer->_clip_area = clip;

    /* The Roller repeats its options internally. Follow its label during drags and animations. */
    int32_t line_height = ui_font_zh_20.line_height;
    int32_t step = line_height + lv_obj_get_style_text_line_space(roller, LV_PART_MAIN);
    int32_t first_center = options.y1 + line_height / 2;
    int32_t x = bounds.x1 + lv_area_get_width(&bounds) / 2;
    int32_t y = bounds.y1 + lv_area_get_height(&bounds) / 2;
    int32_t center_row = (y - first_center + step / 2) / step;
    int32_t first_row = LV_MAX(0, (bounds.y1 - first_center) / step - 1);
    for (int32_t row = first_row; first_center + row * step <= bounds.y2 + step / 2; ++row) {
        int32_t row_center = first_center + row * step;
        if (row_center > options.y2) break;
        draw_roller_card(layer, x, row_center, LV_ABS(row - center_row), (unsigned)row % UI_SETTINGS_COUNT);
    }
    layer->_clip_area = saved_clip;
}

static void roller_event(lv_event_t *event)
{
    lv_obj_t *roller = lv_event_get_current_target(event);
    lv_indev_t *input = lv_indev_active();
    lv_indev_type_t type = lv_indev_get_type(input);
    lv_event_code_t code = lv_event_get_code(event);
    uint32_t selection = lv_roller_get_selected(roller);

    if (code == LV_EVENT_PRESSED) {
        roller_center_tap = false;
        if (type == LV_INDEV_TYPE_POINTER) {
            lv_point_t point;
            lv_area_t bounds;
            lv_indev_get_point(input, &point);
            lv_obj_get_coords(roller, &bounds);
            int32_t height = lv_area_get_height(&bounds);
            int32_t center = bounds.y1 + height / 2;
            roller_center_tap = LV_ABS(point.y - center) < height / (2 * UI_SETTINGS_ROLLER_ROWS);
            roller_pressed_selection = selection;
        }
    } else if (code == LV_EVENT_PRESSING && roller_center_tap) {
        lv_point_t movement;
        lv_indev_get_vect(input, &movement);
        if (movement.x || movement.y) roller_center_tap = false;
    } else if (code == LV_EVENT_SHORT_CLICKED) {
        if (type == LV_INDEV_TYPE_ENCODER ||
            (roller_center_tap && selection == roller_pressed_selection)) {
            activate_option(selection);
        }
        roller_center_tap = false;
        lv_group_set_editing(group, true);
    }
}

static void create_roller(void)
{
    char options[UI_SETTINGS_COUNT * 16];
    size_t offset = 0;
    for (unsigned i = 0; i < UI_SETTINGS_COUNT; ++i) {
        int written = lv_snprintf(options + offset, sizeof(options) - offset,
                                  "%s%s", i == 0 ? "" : "\n", names[i]);
        if (written < 0 || (size_t)written >= sizeof(options) - offset) return;
        offset += (size_t)written;
    }

    lv_obj_t *roller = lv_roller_create(root);
    lv_obj_remove_style_all(roller);
    lv_obj_set_width(roller, 212);
    lv_obj_set_style_text_font(roller, &ui_font_zh_20, LV_PART_MAIN);
    lv_obj_set_style_text_opa(roller, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_text_align(roller, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_line_space(roller, 34, LV_PART_MAIN);
    lv_obj_set_style_anim_duration(roller, 180, LV_PART_MAIN);
    lv_obj_set_style_text_opa(roller, LV_OPA_TRANSP, LV_PART_SELECTED);
    lv_roller_set_options(roller, options, LV_ROLLER_MODE_INFINITE);
    /* The moving label invalidates the full card width. */
    lv_obj_set_width(lv_obj_get_child(roller, 0), 212);
    lv_roller_set_visible_row_count(roller, UI_SETTINGS_ROLLER_ROWS);
    lv_obj_center(roller);
    lv_obj_add_event_cb(roller, draw_roller, LV_EVENT_DRAW_POST, NULL);
    lv_obj_add_event_cb(roller, roller_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(roller, roller_event, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(roller, roller_event, LV_EVENT_SHORT_CLICKED, NULL);
    lv_group_add_obj(group, roller);
}
#endif

void ui_settings_set_action_cb(UI_SETTINGS_ACTION_CB callback)
{
    action_cb = callback;
}

void ui_settings_show(void)
{
    if (root != NULL) {
        lv_obj_remove_flag(root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(root);
        bind_encoder();
        ui_status_bar_hide();
        return;
    }
    root = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, 360, 360);
    lv_obj_center(root);
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(root, lv_color_white(), 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    ui_page_add_settings_swipe(root, LV_DIR_RIGHT);
    lv_obj_add_event_cb(root, page_deleted, LV_EVENT_DELETE, NULL);

    group = lv_group_create();
    lv_group_set_wrap(group, true);
#if UI_SETTINGS_LAYOUT == UI_SETTINGS_LAYOUT_RING
    create_ring();
#else
    create_roller();
#endif
    bind_encoder();
    ui_status_bar_hide();
    PR_NOTICE("[SETTINGS] ready: layout=%d, encoder=select/click", UI_SETTINGS_LAYOUT);
}

void ui_settings_hide(void)
{
    if (root == NULL) return;
#if UI_SETTINGS_LAYOUT == UI_SETTINGS_LAYOUT_RING && UI_SETTINGS_RING_ANIMATION
    lv_anim_delete(root, position_ring);
    lv_obj_t *focused = lv_group_get_focused(group);
    if (focused != NULL) {
        position_ring(root, -(int32_t)(uintptr_t)lv_obj_get_user_data(focused) * RING_STEP);
    }
#endif
    restore_encoder();
    lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
}
