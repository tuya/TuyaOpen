#include "ui_ota_page.h"
#include "components/ui_icon.h"
#include "components/ui_page_input.h"
#include "components/ui_status_bar.h"
#include "components/ui_version_row.h"
#include "ui_app.h"
#include <string.h>

enum { VERSION_CAPACITY = 24 };

static struct {
    lv_obj_t *root;
    lv_obj_t *icon;
    lv_obj_t *version_row;
    lv_obj_t *heading;
    lv_obj_t *version;
    lv_obj_t *bar;
    lv_obj_t *percent;
    lv_obj_t *hint;
    lv_obj_t *later_button;
    UI_PAGE_INPUT_T input;
    lv_timer_t *version_timer;
} page;

static UI_OTA_STATE_T state = UI_OTA_CHECKING;
static uint8_t progress;
static char current_version[VERSION_CAPACITY] = "V1.0.0";
static char available_version[VERSION_CAPACITY] = "V1.0.0";
static uint32_t sequence;
static uint32_t active_check;
static UI_OTA_CHECK_CB check_cb;

static void cancel_check(void)
{
    if (active_check == 0U) return;
    active_check = 0U;
    lv_timer_pause(page.version_timer);
    if (check_cb != NULL) check_cb(0U);
}

void ui_ota_check_complete(uint32_t request, UI_OTA_STATE_T result, const char *version)
{
    if (request == 0U || request != active_check) return;
    cancel_check();
    if (result == UI_OTA_AVAILABLE && version != NULL && ui_ota_set_versions(NULL, version)) {
        ui_ota_set_state(UI_OTA_AVAILABLE);
    } else {
        ui_ota_set_state(result == UI_OTA_IDLE ? UI_OTA_IDLE : UI_OTA_CHECK_FAILED);
    }
}

void ui_ota_check_disconnected(void)
{
    ui_ota_check_complete(active_check, UI_OTA_CHECK_FAILED, NULL);
}

static void check_timeout(lv_timer_t *timer)
{
    (void)timer;
    ui_ota_check_complete(active_check, UI_OTA_CHECK_FAILED, NULL);
}

static void start_check(void)
{
    cancel_check();
    ui_ota_set_state(UI_OTA_CHECKING);
    if (++sequence == 0U) ++sequence;
    active_check = sequence;
    lv_timer_reset(page.version_timer);
    lv_timer_resume(page.version_timer);
    if (check_cb != NULL) check_cb(active_check);
    else ui_ota_check_disconnected();
}

static void set_visible(lv_obj_t *obj, bool visible)
{
    if (visible) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void render_progress(void)
{
    if (page.root == NULL || state != UI_OTA_UPDATING) return;
    lv_bar_set_value(page.bar, progress, LV_ANIM_OFF);
    lv_label_set_text_fmt(page.percent, "%u%%", (unsigned)progress);
}

static void render_state(void)
{
    if (page.root == NULL) return;
    bool updating = state == UI_OTA_UPDATING;
    bool preparing = updating && progress == 0U;
    bool failed = state == UI_OTA_FAILED || state == UI_OTA_CHECK_FAILED;
    bool checking = state == UI_OTA_CHECKING;
    const UI_ICON_GLYPH_T *icon = &ui_icon_glyphs[failed ? UI_ICON_OTA_ERROR : UI_ICON_OTA];
    lv_obj_set_style_text_font(page.icon, icon->font, 0);
    lv_obj_set_style_text_color(page.icon, lv_color_hex(icon->rgb), 0);
    lv_label_set_text_static(page.icon, icon->text);
    lv_obj_align(page.icon, LV_ALIGN_TOP_MID, 0, failed ? 101 : 111);
    lv_obj_align(page.version_row, LV_ALIGN_TOP_MID, 0, preparing ? 200 : 180);
    set_visible(page.version_row, !updating || preparing);
    set_visible(page.version, state == UI_OTA_IDLE || state == UI_OTA_AVAILABLE);
    set_visible(page.bar, updating && !preparing);
    set_visible(page.percent, updating && !preparing);
    set_visible(page.later_button, failed);
    set_visible(page.hint, !checking && state != UI_OTA_CHECK_FAILED);
    lv_obj_set_style_text_font(page.heading, preparing ? &ui_font_ota_status_32 : &ui_font_zh_32, 0);
    lv_obj_set_style_text_color(page.hint, lv_color_hex(updating ? 0xFBBF24 : 0x5C6C83), 0);
    lv_obj_set_style_text_color(page.heading, lv_color_hex(failed ? 0xF87171 : 0xFFFFFF), 0);

    switch (state) {
        case UI_OTA_CHECKING:
            lv_label_set_text_static(page.heading, "正在检测版本...");
            break;
        case UI_OTA_IDLE:
            lv_label_set_text_static(page.heading, "版本");
            lv_label_set_text(page.version, current_version);
            lv_label_set_text_static(page.hint, "已是最新版本");
            break;
        case UI_OTA_AVAILABLE:
            lv_label_set_text_static(page.heading, "发现新版本");
            lv_label_set_text(page.version, available_version);
            lv_label_set_text_static(page.hint, "请在涂鸦APP上进行更新");
            break;
        case UI_OTA_UPDATING:
            lv_label_set_text_static(page.heading, preparing ? "正在准备升级" : "升级中");
            lv_label_set_text_static(page.hint, preparing ? "请勿关机!" : "升级中,请勿关机!");
            render_progress();
            break;
        case UI_OTA_CHECK_FAILED:
            lv_label_set_text_static(page.heading, "检测失败");
            break;
        case UI_OTA_FAILED:
            lv_label_set_text_static(page.heading, "升级失败");
            lv_label_set_text_static(page.hint, "版本并未变更");
            break;
    }
}

static void page_deleted(lv_event_t *event)
{
    (void)event;
    cancel_check();
    lv_timer_delete(page.version_timer);
    ui_page_input_destroy(&page.input);
    page.root = NULL;
}

static lv_obj_t *create_label(const lv_font_t *font, lv_align_t align, int y)
{
    lv_obj_t *label = lv_label_create(page.root);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(label, align, 0, y);
    return label;
}

static void later_clicked(lv_event_t *event)
{
    (void)event;
    if (state == UI_OTA_CHECK_FAILED) start_check();
    else ui_app_show_settings();
}

static void create_later_button(void)
{
    lv_obj_t *button = lv_button_create(page.root);
    page.later_button = button;
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button, LV_SIZE_CONTENT, 41);
    lv_obj_set_style_radius(button, 22, 0);
    lv_obj_set_style_border_width(button, 0, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0xFBBF24), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_set_style_pad_left(button, 15, 0);
    lv_obj_set_style_pad_right(button, 15, 0);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_align(button, LV_ALIGN_BOTTOM_MID, 0, -90);
    lv_obj_add_event_cb(button, later_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *label = lv_label_create(button);
    lv_obj_set_style_text_font(label, &ui_font_zh_20, 0);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
    lv_label_set_text_static(label, "稍后再试");
    lv_obj_center(label);
}

static void create_page(void)
{
    page.root = ui_page_create_root();
    lv_obj_add_event_cb(page.root, page_deleted, LV_EVENT_DELETE, NULL);
    page.version_timer = lv_timer_create(check_timeout, 15000, NULL);
    lv_timer_pause(page.version_timer);
    ui_page_input_init(&page.input);
    lv_group_add_obj(page.input.group, page.root);

    lv_label_set_text_static(create_label(&ui_font_zh_26, LV_ALIGN_TOP_MID, 68), "OTA");
    page.icon = ui_icon_create(page.root, UI_ICON_OTA);
    page.version_row = ui_version_row_create(page.root, &page.heading, &page.version);
    lv_obj_align(page.version_row, LV_ALIGN_TOP_MID, 0, 180);

    page.bar = lv_bar_create(page.root);
    lv_obj_remove_style_all(page.bar);
    lv_obj_set_size(page.bar, 230, 18);
    lv_obj_align(page.bar, LV_ALIGN_TOP_MID, 0, 194);
    lv_bar_set_range(page.bar, 0, 100);
    lv_obj_set_style_bg_color(page.bar, lv_color_hex(0x334155), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(page.bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(page.bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(page.bar, lv_color_hex(0xFBBF24), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(page.bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(page.bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_add_flag(page.bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(page.bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS | LV_OBJ_FLAG_GESTURE_BUBBLE);
    page.percent = create_label(&ui_font_value_bold_48, LV_ALIGN_BOTTOM_MID, -84);
    page.hint = create_label(&ui_font_zh_16, LV_ALIGN_BOTTOM_MID, -43);
    create_later_button();
    render_state();
}

void ui_ota_page_set_check_cb(UI_OTA_CHECK_CB callback)
{
    check_cb = callback;
}

lv_obj_t *ui_ota_page_show(void)
{
    if (page.root == NULL) {
        create_page();
    } else {
        lv_obj_remove_flag(page.root, LV_OBJ_FLAG_HIDDEN);
    }
    ui_page_input_activate(&page.input, false);
    ui_status_bar_show();
    if (state != UI_OTA_UPDATING && state != UI_OTA_FAILED) {
        start_check();
    }
    return page.root;
}

void ui_ota_page_hide(void)
{
    if (page.root == NULL) return;
    cancel_check();
    if (state == UI_OTA_FAILED) ui_ota_set_state(UI_OTA_CHECKING);
    ui_page_input_deactivate(&page.input);
    lv_obj_add_flag(page.root, LV_OBJ_FLAG_HIDDEN);
}

void ui_ota_set_state(UI_OTA_STATE_T next)
{
    if ((unsigned)next > UI_OTA_CHECK_FAILED || next == state) return;
    if (next != UI_OTA_CHECKING) cancel_check();
    if (next == UI_OTA_UPDATING) progress = 0U;
    state = next;
    render_state();
}

static bool normalize_version(char output[VERSION_CAPACITY], const char *source)
{
    if (*source == 'v' || *source == 'V') ++source;
    output[0] = 'V';
    size_t length = 1;
    bool digit = false;
    for (; *source != '\0'; ++source) {
        if (length == VERSION_CAPACITY - 1) return false;
        if (*source >= '0' && *source <= '9') digit = true;
        else if (*source == '.' && digit) digit = false;
        else return false;
        output[length++] = *source;
    }
    output[length] = '\0';
    return digit;
}

bool ui_ota_set_versions(const char *current, const char *available)
{
    char next_current[VERSION_CAPACITY], next_available[VERSION_CAPACITY];
    if (current != NULL && !normalize_version(next_current, current)) return false;
    if (available != NULL && !normalize_version(next_available, available)) return false;
    if (current != NULL) strcpy(current_version, next_current);
    if (available != NULL) {
        strcpy(available_version, next_available);
    }
    if (state == UI_OTA_IDLE && available != NULL) ui_ota_set_state(UI_OTA_AVAILABLE);
    else if (state == UI_OTA_IDLE || state == UI_OTA_AVAILABLE) render_state();
    return true;
}

void ui_ota_set_progress(uint8_t value)
{
    cancel_check();
    uint8_t next = value > 100U ? 100U : value;
    if (state == UI_OTA_UPDATING) {
        if (progress == next) return;
        bool was_preparing = progress == 0U;
        progress = next;
        if (was_preparing != (next == 0U)) render_state();
        else render_progress();
    } else {
        progress = next;
        state = UI_OTA_UPDATING;
        render_state();
    }
}

uint8_t ui_ota_get_progress(void)
{
    return progress;
}

bool ui_ota_is_updating(void)
{
    return state == UI_OTA_UPDATING;
}
