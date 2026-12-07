#include "ui_level_page.h"
#include "components/ui_page_input.h"
#include "components/ui_status_bar.h"
#include "components/ui_icon.h"
#include "ui_app.h"
#include "tal_api.h"

enum {
    LEVEL_TRACK_WIDTH = 230,
    LEVEL_TRACK_HEIGHT = 18,
    LEVEL_KNOB_SIZE = 28,
    LEVEL_KNOB_PAD = (LEVEL_KNOB_SIZE - LEVEL_TRACK_HEIGHT) / 2,
};

typedef struct {
    lv_obj_t *root;
    lv_obj_t *track;
    lv_obj_t *icon;
    lv_obj_t *value_label;
    UI_PAGE_INPUT_T input;
    UI_LEVEL_KIND_T kind;
} LEVEL_PAGE_T;

static LEVEL_PAGE_T pages[UI_LEVEL_COUNT];
static uint8_t values[UI_LEVEL_COUNT] = {
    [UI_LEVEL_VOLUME] = 50U, [UI_LEVEL_BRIGHTNESS] = 50U,
};
static const char *const titles[UI_LEVEL_COUNT] = {
    [UI_LEVEL_VOLUME] = "音量", [UI_LEVEL_BRIGHTNESS] = "亮度",
};
static const UI_ICON_ID_T icons[UI_LEVEL_COUNT] = {
    [UI_LEVEL_VOLUME] = UI_ICON_VOLUME,
    [UI_LEVEL_BRIGHTNESS] = UI_ICON_BRIGHTNESS,
};

static UI_LEVEL_CHANGED_CB changed_cb;

static void refresh_value(LEVEL_PAGE_T *page)
{
    unsigned value = values[page->kind];
    if (page->kind == UI_LEVEL_VOLUME) {
        const UI_ICON_GLYPH_T *glyph = &ui_icon_glyphs[value == 0U ? UI_ICON_VOLUME_MUTE : UI_ICON_VOLUME];
        lv_label_set_text_static(page->icon, glyph->text);
        lv_label_set_text_fmt(page->value_label, "%u", value);
    } else {
        ui_icon_set(page->icon, value == 0U ? UI_ICON_BRIGHTNESS_MIN : UI_ICON_BRIGHTNESS);
        lv_obj_align(page->icon, LV_ALIGN_TOP_MID, 0, value == 0U ? 123 : 111);
        lv_label_set_text_fmt(page->value_label, "%u%%", value);
    }
    lv_obj_align(page->value_label, LV_ALIGN_BOTTOM_MID, 0, -84);
}

static void slider_event(lv_event_t *event)
{
    LEVEL_PAGE_T *page = lv_event_get_user_data(event);
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_VALUE_CHANGED) {
        uint8_t value = (uint8_t)lv_slider_get_value(page->track);
        if (value != values[page->kind]) {
            values[page->kind] = value;
            refresh_value(page);
            if (changed_cb != NULL) changed_cb(page->kind, value);
        }
    } else if (code == LV_EVENT_RELEASED) {
        PR_INFO("[LEVEL] %s=%u", titles[page->kind], (unsigned)values[page->kind]);
        lv_indev_t *input = lv_indev_active();
        if (input != NULL && lv_indev_get_type(input) == LV_INDEV_TYPE_ENCODER) {
            ui_app_show_settings();
        } else {
            /* Pointer focus leaves edit mode; restore direct knob adjustment. */
            lv_group_set_editing(page->input.group, true);
        }
    }
}

static void page_deleted(lv_event_t *event)
{
    LEVEL_PAGE_T *page = lv_event_get_user_data(event);
    ui_page_input_destroy(&page->input);
    page->root = NULL;
    page->track = NULL;
    page->icon = NULL;
    page->value_label = NULL;
}

static void build_track(LEVEL_PAGE_T *page)
{
    lv_color_t accent = lv_color_hex(page->kind == UI_LEVEL_VOLUME ? 0x5EEAD4 : 0xFBBF24);
    page->icon = ui_icon_create(page->root, icons[page->kind]);
    lv_obj_align(page->icon, LV_ALIGN_TOP_MID, 0, 111);

    lv_obj_t *track = lv_slider_create(page->root);
    page->track = track;
    lv_obj_remove_style_all(track);
    lv_obj_set_size(track, LEVEL_TRACK_WIDTH, LEVEL_TRACK_HEIGHT);
    lv_obj_align(track, LV_ALIGN_TOP_MID, 0, 194);
    lv_bar_set_range(track, 0, 100);
    lv_bar_set_value(track, values[page->kind], LV_ANIM_OFF);
    lv_obj_set_style_bg_color(track, lv_color_hex(0x334155), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(track, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(track, accent, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(track, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_remove_flag(track, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(track, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(track, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    /* LVGL uses the track height plus the knob padding for the diameter. */
    lv_obj_set_style_pad_all(track, LEVEL_KNOB_PAD, LV_PART_KNOB);
    lv_obj_add_event_cb(track, slider_event, LV_EVENT_ALL, page);
    lv_group_add_obj(page->input.group, track);

    page->value_label = lv_label_create(page->root);
    lv_obj_set_style_text_font(page->value_label, &ui_font_value_bold_48, 0);
    refresh_value(page);
    lv_obj_t *hint = lv_label_create(page->root);
    lv_obj_set_style_text_font(hint, &ui_font_zh_16, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x5C6C83), 0);
    lv_label_set_text_static(hint, "滚动滚轮或滑动滑块");
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -43);
}

void ui_level_page_show(UI_LEVEL_KIND_T kind)
{
    if ((unsigned)kind >= UI_LEVEL_COUNT) return;
    LEVEL_PAGE_T *page = &pages[kind];
    if (page->root == NULL) {
        page->kind = kind;
        page->root = ui_page_create_root();
        lv_obj_add_event_cb(page->root, page_deleted, LV_EVENT_DELETE, page);
        ui_page_input_init(&page->input);

        lv_obj_t *title = lv_label_create(page->root);
        lv_obj_set_style_text_font(title, &ui_font_zh_26, 0);
        lv_label_set_text_static(title, titles[kind]);
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 68);

        build_track(page);
        PR_NOTICE("[LEVEL] ready %s", titles[kind]);
    } else {
        lv_obj_remove_flag(page->root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(page->root);
    }
    ui_page_input_activate(&page->input, true);
    ui_status_bar_show();
}

void ui_level_page_hide(void)
{
    for (unsigned i = 0U; i < UI_LEVEL_COUNT; ++i) {
        if (pages[i].root != NULL) {
            ui_page_input_deactivate(&pages[i].input);
            lv_obj_add_flag(pages[i].root, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void ui_level_page_set_value(UI_LEVEL_KIND_T kind, uint8_t value)
{
    if ((unsigned)kind >= UI_LEVEL_COUNT) return;
    values[kind] = value > 100U ? 100U : value;
    if (pages[kind].root != NULL) {
        lv_bar_set_value(pages[kind].track, values[kind], LV_ANIM_OFF);
        lv_obj_invalidate(pages[kind].track);
        refresh_value(&pages[kind]);
    }
}

uint8_t ui_level_page_get_value(UI_LEVEL_KIND_T kind)
{
    return (unsigned)kind < UI_LEVEL_COUNT ? values[kind] : 0U;
}

void ui_level_page_set_changed_cb(UI_LEVEL_CHANGED_CB callback)
{
    changed_cb = callback;
}
