#include "ui_level_page.h"
#include "components/ui_page_input.h"
#include "components/ui_status_bar.h"
#include "components/ui_icon.h"
#include "ui_app.h"
#include "tal_api.h"

LV_FONT_DECLARE(ui_font_vision_16);

enum {
    LEVEL_TRACK_WIDTH = 230,
    LEVEL_TRACK_HEIGHT = 18,
    LEVEL_TOUCH_PADDING = 16,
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
    bool touch_active;
    bool touch_changed;
    int deferred_value;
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

#ifdef ENABLE_LVGL_ENCODER
static struct {
    lv_obj_t *root;
    UI_PAGE_INPUT_T input;
    lv_obj_t *toggle_label;
    lv_obj_t *sound_label;
    bool enabled;
    UI_ENCODER_SOUND_T sound;
    void (*changed)(bool enabled, UI_ENCODER_SOUND_T sound);
} encoder_sound = {.sound = UI_ENCODER_SOUND_RATCHET};
static lv_obj_t *volume_hint;
static lv_obj_t *volume_entry;
static struct {
    lv_obj_t *root;
    UI_PAGE_INPUT_T input;
    lv_obj_t *rows[UI_ENCODER_SOUND_COUNT];
    lv_obj_t *check;
    UI_ENCODER_SOUND_T preview;
} tone_picker;

static const char *const sound_names[UI_ENCODER_SOUND_COUNT] = {
    [UI_ENCODER_SOUND_RATCHET] = "棘轮扳手",
    [UI_ENCODER_SOUND_CYLINDER] = "手枪转轮",
    [UI_ENCODER_SOUND_BEAD] = "转珠",
    [UI_ENCODER_SOUND_BUBBLEPOP] = "泡泡",
};

static lv_obj_t *sound_button(lv_obj_t *parent, int width, int height)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button, width, height);
    lv_obj_set_style_radius(button, 14, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x182B45), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x0F766E), LV_STATE_FOCUSED);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    return button;
}

void ui_level_page_set_encoder_sound(bool enabled, UI_ENCODER_SOUND_T sound)
{
    if ((unsigned)sound >= UI_ENCODER_SOUND_COUNT) return;
    encoder_sound.enabled = enabled;
    encoder_sound.sound = sound;
    if (encoder_sound.toggle_label == NULL) return;
    lv_label_set_text_static(encoder_sound.toggle_label, enabled ? "开启" : "关闭");
    lv_obj_set_style_text_color(encoder_sound.toggle_label,
                                lv_color_hex(enabled ? 0x5EEAD4 : 0xB0BFD1), 0);
    lv_label_set_text_static(encoder_sound.sound_label, sound_names[sound]);
}

void ui_level_page_set_encoder_sound_cb(void (*callback)(bool enabled, UI_ENCODER_SOUND_T sound))
{
    encoder_sound.changed = callback;
}

static void commit_sound(bool enabled, UI_ENCODER_SOUND_T sound)
{
    ui_level_page_set_encoder_sound(enabled, sound);
    if (encoder_sound.changed != NULL) encoder_sound.changed(enabled, sound);
}

static void encoder_sound_clicked(lv_event_t *event)
{
    if (lv_event_get_user_data(event) != NULL) {
        ui_app_show_page(UI_APP_ENCODER_TONE);
    } else {
        commit_sound(!encoder_sound.enabled, encoder_sound.sound);
    }
}

static lv_obj_t *encoder_sound_row(int y, const char *name, bool change_sound)
{
    lv_obj_t *row = sound_button(encoder_sound.root, 232, 48);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_t *label = lv_label_create(row);
    lv_obj_set_style_text_font(label, &ui_font_vision_16, 0);
    lv_label_set_text_static(label, name);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 16, 0);
    lv_obj_t *value = lv_label_create(row);
    lv_obj_set_style_text_font(value, &ui_font_vision_16, 0);
    lv_obj_align(value, LV_ALIGN_RIGHT_MID, change_sound ? -36 : -16, 0);
    if (change_sound) {
        lv_obj_t *arrow = lv_label_create(row);
        lv_label_set_text_static(arrow, LV_SYMBOL_RIGHT);
        lv_obj_align(arrow, LV_ALIGN_RIGHT_MID, -14, 0);
    }
    lv_group_add_obj(encoder_sound.input.group, row);
    lv_obj_add_event_cb(row, encoder_sound_clicked, LV_EVENT_SHORT_CLICKED,
                        change_sound ? row : NULL);
    return value;
}

static void encoder_sound_navigate(lv_event_t *event)
{
    UI_APP_PAGE_T destination = (UI_APP_PAGE_T)(uintptr_t)lv_event_get_user_data(event);
    ui_app_show_page(destination);
}

static void encoder_sound_deleted(lv_event_t *event)
{
    (void)event;
    ui_page_input_destroy(&encoder_sound.input);
    encoder_sound.root = NULL;
    encoder_sound.toggle_label = NULL;
    encoder_sound.sound_label = NULL;
}

lv_obj_t *ui_level_page_show_encoder_sound(void)
{
    if (encoder_sound.root == NULL) {
        encoder_sound.root = ui_page_create_root();
        lv_obj_add_event_cb(encoder_sound.root, encoder_sound_deleted, LV_EVENT_DELETE, NULL);
        ui_page_input_init(&encoder_sound.input);

        lv_obj_t *title = lv_label_create(encoder_sound.root);
        lv_obj_set_style_text_font(title, &ui_font_vision_16, 0);
        lv_label_set_text_static(title, "编码器音效");
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 84);

        encoder_sound.toggle_label = encoder_sound_row(132, "音效开关", false);
        encoder_sound.sound_label = encoder_sound_row(198, "音色", true);
        ui_level_page_set_encoder_sound(encoder_sound.enabled, encoder_sound.sound);

        lv_obj_t *back = sound_button(encoder_sound.root, 40, 40);
        lv_obj_align(back, LV_ALIGN_TOP_MID, -104, 73);
        lv_obj_t *arrow = lv_label_create(back);
        lv_label_set_text_static(arrow, LV_SYMBOL_LEFT);
        lv_obj_center(arrow);
        lv_group_add_obj(encoder_sound.input.group, back);
        lv_obj_add_event_cb(back, encoder_sound_navigate, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)UI_APP_VOLUME);
        lv_group_focus_obj(back);

        lv_obj_t *hint = lv_label_create(encoder_sound.root);
        lv_obj_set_style_text_font(hint, &ui_font_vision_16, 0);
        lv_obj_set_style_text_color(hint, lv_color_hex(0x8296AF), 0);
        lv_label_set_text_static(hint, "滚动选择，按下确认");
        lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -48);
    } else {
        lv_obj_remove_flag(encoder_sound.root, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_t *label = ui_app_get_page() == UI_APP_ENCODER_TONE ? encoder_sound.sound_label :
                                                                  encoder_sound.toggle_label;
    lv_group_focus_obj(lv_obj_get_parent(label));
    ui_page_input_activate(&encoder_sound.input, false);
    ui_status_bar_show();
    return encoder_sound.root;
}

static void tone_event(lv_event_t *event)
{
    UI_ENCODER_SOUND_T sound = (UI_ENCODER_SOUND_T)(uintptr_t)lv_event_get_user_data(event);
    if (lv_event_get_code(event) == LV_EVENT_FOCUSED) {
        if (ui_app_get_page() == UI_APP_ENCODER_TONE) tone_picker.preview = sound;
    } else {
        commit_sound(encoder_sound.enabled, sound);
        ui_app_show_page(UI_APP_ENCODER_SOUND);
    }
}

/* Coalesce quick turns. Only an explicit click updates the saved selection. */
UI_ENCODER_SOUND_T ui_level_page_take_preview(void)
{
    UI_ENCODER_SOUND_T sound = tone_picker.preview;
    tone_picker.preview = UI_ENCODER_SOUND_COUNT;
    return sound;
}

static void tone_deleted(lv_event_t *event)
{
    (void)event;
    ui_page_input_destroy(&tone_picker.input);
    tone_picker.root = NULL;
}

lv_obj_t *ui_level_page_show_encoder_tone(void)
{
    if (tone_picker.root == NULL) {
        lv_obj_t *root = ui_page_create_root();
        tone_picker.root = root;
        lv_obj_add_event_cb(root, tone_deleted, LV_EVENT_DELETE, NULL);
        ui_page_input_init(&tone_picker.input);
        lv_obj_t *title = lv_label_create(root);
        lv_obj_set_style_text_font(title, &ui_font_vision_16, 0);
        lv_label_set_text_static(title, "音色选择");
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 69);

        lv_obj_t *back = sound_button(root, 40, 40);
        lv_obj_align(back, LV_ALIGN_TOP_MID, -94, 58);
        lv_obj_t *arrow = lv_label_create(back);
        lv_label_set_text_static(arrow, LV_SYMBOL_LEFT);
        lv_obj_center(arrow);
        lv_obj_add_event_cb(back, encoder_sound_navigate, LV_EVENT_SHORT_CLICKED,
                            (void *)(uintptr_t)UI_APP_ENCODER_SOUND);

        for (unsigned i = 0; i < UI_ENCODER_SOUND_COUNT; ++i) {
            lv_obj_t *row = sound_button(root, 220, 42);
            tone_picker.rows[i] = row;
            lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 102 + 48 * i);
            lv_obj_t *label = lv_label_create(row);
            lv_obj_set_style_text_font(label, &ui_font_vision_16, 0);
            lv_label_set_text_static(label, sound_names[i]);
            lv_obj_align(label, LV_ALIGN_LEFT_MID, 18, 0);
            lv_group_add_obj(tone_picker.input.group, row);
            lv_obj_add_event_cb(row, tone_event, LV_EVENT_FOCUSED, (void *)(uintptr_t)i);
            lv_obj_add_event_cb(row, tone_event, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)i);
        }
        tone_picker.check = lv_label_create(root);
        lv_label_set_text_static(tone_picker.check, LV_SYMBOL_OK);
        lv_obj_remove_flag(tone_picker.check, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *hint = lv_label_create(root);
        lv_obj_set_style_text_font(hint, &ui_font_vision_16, 0);
        lv_obj_set_style_text_color(hint, lv_color_hex(0x8296AF), 0);
        lv_label_set_text_static(hint, "旋转试听，按下确认");
        lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -40);
    }
    lv_obj_remove_flag(tone_picker.root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *selected = tone_picker.rows[encoder_sound.sound];
    lv_obj_set_parent(tone_picker.check, selected);
    lv_obj_align(tone_picker.check, LV_ALIGN_RIGHT_MID, -18, 0);
    lv_group_focus_obj(selected);
    tone_picker.preview = UI_ENCODER_SOUND_COUNT;
    ui_page_input_activate(&tone_picker.input, false);
    ui_status_bar_show();
    return tone_picker.root;
}

void ui_level_page_hide_encoder_tone(void)
{
    ui_page_input_deactivate(&tone_picker.input);
    lv_obj_add_flag(tone_picker.root, LV_OBJ_FLAG_HIDDEN);
}
#endif

static bool has_encoder_sound(const LEVEL_PAGE_T *page)
{
#ifdef ENABLE_LVGL_ENCODER
    return page != NULL && page->kind == UI_LEVEL_VOLUME;
#else
    (void)page;
    return false;
#endif
}

static void refresh_value(LEVEL_PAGE_T *page, bool refresh_icon)
{
    unsigned value = values[page->kind];
    if (page->kind == UI_LEVEL_VOLUME) {
        if (refresh_icon) {
            const UI_ICON_GLYPH_T *glyph = &ui_icon_glyphs[value == 0U ? UI_ICON_VOLUME_MUTE : UI_ICON_VOLUME];
            lv_label_set_text_static(page->icon, glyph->text);
        }
        lv_label_set_text_fmt(page->value_label, "%u", value);
    } else {
        if (refresh_icon) {
            ui_icon_set(page->icon, value == 0U ? UI_ICON_BRIGHTNESS_MIN : UI_ICON_BRIGHTNESS);
            lv_obj_align(page->icon, LV_ALIGN_TOP_MID, 0, value == 0U ? 123 : 111);
        }
        lv_label_set_text_fmt(page->value_label, "%u%%", value);
    }
    lv_obj_align(page->value_label, LV_ALIGN_BOTTOM_MID, 0, -84);
}

static void finish_touch(LEVEL_PAGE_T *page)
{
    if (page == NULL || !page->touch_active) return;
    page->touch_active = false;
    if (page->touch_changed) {
        if (changed_cb != NULL) changed_cb(page->kind, values[page->kind], true);
    } else if (page->deferred_value >= 0) {
        ui_level_page_set_value(page->kind, (uint8_t)page->deferred_value);
    }
    page->touch_changed = false;
    page->deferred_value = -1;
}

static void slider_event(lv_event_t *event)
{
    LEVEL_PAGE_T *page = lv_event_get_user_data(event);
    lv_event_code_t code = lv_event_get_code(event);
    lv_indev_t *active = lv_indev_active();
    if (code == LV_EVENT_PRESSED && active != NULL &&
        lv_indev_get_type(active) == LV_INDEV_TYPE_POINTER) {
        page->touch_active = true;
        page->touch_changed = false;
        page->deferred_value = -1;
    } else if (code == LV_EVENT_VALUE_CHANGED) {
        uint8_t value = (uint8_t)lv_slider_get_value(page->track);
        uint8_t previous = values[page->kind];
        if (value != previous) {
            values[page->kind] = value;
            refresh_value(page, (value == 0U) != (previous == 0U));
            if (page->touch_active) page->touch_changed = true;
            if (changed_cb != NULL) changed_cb(page->kind, value, !page->touch_active);
        }
    } else if (code == LV_EVENT_RELEASED) {
        finish_touch(page);
        PR_INFO("[LEVEL] %s=%u", titles[page->kind], (unsigned)values[page->kind]);
        lv_indev_t *input = lv_indev_active();
        if (input != NULL && lv_indev_get_type(input) == LV_INDEV_TYPE_ENCODER) {
#ifdef ENABLE_LVGL_ENCODER
            if (page->kind != UI_LEVEL_VOLUME) {
                ui_app_show_settings();
            }
#else
            ui_app_show_settings();
#endif
        } else {
            /* Pointer focus leaves edit mode; restore direct knob adjustment. */
            lv_group_set_editing(page->input.group, true);
        }
    } else if (code == LV_EVENT_PRESS_LOST || code == LV_EVENT_INDEV_RESET) {
        finish_touch(page);
    }
#ifdef ENABLE_LVGL_ENCODER
    if (!has_encoder_sound(page) || volume_hint == NULL) return;
    if (code == LV_EVENT_SHORT_CLICKED) {
        if (active != NULL && lv_indev_get_type(active) == LV_INDEV_TYPE_ENCODER) {
            lv_group_focus_obj(volume_entry);
        }
    } else if (code == LV_EVENT_FOCUSED || code == LV_EVENT_DEFOCUSED) {
        bool editing = code == LV_EVENT_FOCUSED && lv_group_get_editing(page->input.group);
        lv_label_set_text_static(volume_hint, editing ? "旋转调节，按下完成" :
                                 code == LV_EVENT_FOCUSED ? "旋转选择，按下调节" : "旋转选择，按下进入");
    }
#endif
}

static void page_deleted(lv_event_t *event)
{
    LEVEL_PAGE_T *page = lv_event_get_user_data(event);
    page->touch_active = false;
    page->touch_changed = false;
    page->deferred_value = -1;
#ifdef ENABLE_LVGL_ENCODER
    if (has_encoder_sound(page)) {
        volume_hint = NULL;
        volume_entry = NULL;
    }
#endif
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
    lv_obj_add_flag(track, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_set_ext_click_area(track, LEVEL_TOUCH_PADDING);
    lv_obj_set_style_bg_color(track, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(track, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    /* LVGL uses the track height plus the knob padding for the diameter. */
    lv_obj_set_style_pad_all(track, LEVEL_KNOB_PAD, LV_PART_KNOB);
    lv_obj_add_event_cb(track, slider_event, LV_EVENT_ALL, page);
    lv_group_add_obj(page->input.group, track);

    page->value_label = lv_label_create(page->root);
    lv_obj_set_style_text_font(page->value_label, &ui_font_value_bold_48, 0);
    lv_obj_align(page->value_label, LV_ALIGN_BOTTOM_MID, 0, -84);
    refresh_value(page, true);
    lv_obj_t *hint = lv_label_create(page->root);
#ifdef ENABLE_LVGL_ENCODER
    if (has_encoder_sound(page)) {
        lv_obj_set_style_outline_width(track, 2, LV_STATE_FOCUSED);
        lv_obj_set_style_outline_pad(track, 7, LV_STATE_FOCUSED);
        lv_obj_set_style_outline_color(track, accent, LV_STATE_FOCUSED);
        lv_obj_set_style_outline_width(track, 0, LV_STATE_FOCUSED | LV_STATE_EDITED);
        lv_obj_t *entry = sound_button(page->root, 154, 36);
        volume_entry = entry;
        lv_obj_align(entry, LV_ALIGN_BOTTOM_MID, 0, -43);
        lv_obj_t *label = lv_label_create(entry);
        lv_obj_set_style_text_font(label, &ui_font_vision_16, 0);
        lv_label_set_text_static(label, "编码器音效");
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 17, 0);
        lv_obj_t *arrow = lv_label_create(entry);
        lv_label_set_text_static(arrow, LV_SYMBOL_RIGHT);
        lv_obj_align(arrow, LV_ALIGN_RIGHT_MID, -15, 0);
        lv_group_add_obj(page->input.group, entry);
        lv_obj_add_event_cb(entry, encoder_sound_navigate, LV_EVENT_SHORT_CLICKED,
                            (void *)(uintptr_t)UI_APP_ENCODER_SOUND);
        volume_hint = hint;
        lv_obj_set_style_text_font(hint, &ui_font_vision_16, 0);
        lv_obj_set_style_text_color(hint, lv_color_hex(0x8296AF), 0);
        lv_label_set_text_static(hint, "旋转调节，按下完成");
        lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -17);
        return;
    }
#endif
    lv_obj_set_style_text_font(hint, &ui_font_zh_16, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x5C6C83), 0);
    lv_label_set_text_static(hint, "滚动滚轮或滑动滑块");
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -43);
}

lv_obj_t *ui_level_page_show(UI_LEVEL_KIND_T kind)
{
    if ((unsigned)kind >= UI_LEVEL_COUNT) return NULL;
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
    }
    lv_group_focus_obj(page->track);
    ui_page_input_activate(&page->input, true);
    ui_status_bar_show();
    return page->root;
}

void ui_level_page_hide(UI_LEVEL_KIND_T kind)
{
    if ((unsigned)kind >= UI_LEVEL_COUNT) return;
    LEVEL_PAGE_T *page = &pages[kind];
    if (page->root == NULL) return;
    finish_touch(page);
    ui_page_input_deactivate(&page->input);
    lv_obj_add_flag(page->root, LV_OBJ_FLAG_HIDDEN);
}

#ifdef ENABLE_LVGL_ENCODER
void ui_level_page_hide_encoder_sound(void)
{
    if (encoder_sound.root == NULL) return;
    ui_page_input_deactivate(&encoder_sound.input);
    lv_obj_add_flag(encoder_sound.root, LV_OBJ_FLAG_HIDDEN);
}
#endif

void ui_level_page_set_value(UI_LEVEL_KIND_T kind, uint8_t value)
{
    if ((unsigned)kind >= UI_LEVEL_COUNT) return;
    value = value > 100U ? 100U : value;
    LEVEL_PAGE_T *page = &pages[kind];
    if (page->touch_active) {
        page->deferred_value = (int)value;
        return;
    }
    uint8_t previous = values[kind];
    if (value == previous) return;
    values[kind] = value;
    if (page->root != NULL) {
        lv_slider_set_value(page->track, value, LV_ANIM_OFF);
        refresh_value(page, (value == 0U) != (previous == 0U));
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
