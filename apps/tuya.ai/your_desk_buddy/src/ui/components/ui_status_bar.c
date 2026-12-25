/** @brief Transparent status bar shared by screens via lv_layer_top(). */
#include "ui_status_bar.h"
#include "ui_icon.h"

static lv_obj_t *bar;
static lv_obj_t *time_label;
static lv_obj_t *wifi;
static lv_obj_t *battery;
static lv_subject_t wifi_connected;
static UI_STATUS_BATTERY_LEVEL_T battery_level = UI_STATUS_BATTERY_LOW;
static bool battery_charging;

static void render_wifi(void)
{
    ui_icon_set(wifi, lv_subject_get_int(ui_status_bar_wifi_subject()) ? UI_ICON_WIFI_TOP : UI_ICON_WIFI_DISCONNECTED);
}

static void render_battery(void)
{
    static const UI_ICON_ID_T icons[] = {
        [UI_STATUS_BATTERY_LOW] = UI_ICON_BATTERY_LOW,
        [UI_STATUS_BATTERY_QUARTER] = UI_ICON_BATTERY_QUARTER,
        [UI_STATUS_BATTERY_HALF] = UI_ICON_BATTERY_HALF,
        [UI_STATUS_BATTERY_FULL] = UI_ICON_BATTERY_FULL,
    };
    if (!battery_charging && battery_level == UI_STATUS_BATTERY_EXTERNAL) {
        lv_obj_set_style_text_font(battery, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(battery, lv_color_white(), 0);
        lv_label_set_text_static(battery, LV_SYMBOL_USB);
        return;
    }
    ui_icon_set(battery, battery_charging ? UI_ICON_BATTERY_CHARGING : icons[battery_level]);
    if (battery_charging) {
        lv_obj_set_style_text_color(battery, lv_color_hex(0x5EEAD4), 0);
    } else if (battery_level == UI_STATUS_BATTERY_LOW) {
        lv_obj_set_style_text_color(battery, lv_color_hex(0xF87171), 0);
    }
}

static void bar_deleted(lv_event_t *event)
{
    (void)event;
    bar = NULL;
    time_label = NULL;
    wifi = NULL;
    battery = NULL;
}

void ui_status_bar_show(void)
{
    if (bar != NULL) {
        lv_obj_remove_flag(bar, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    bar = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, lv_pct(100), 22);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 37);
    lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bar, bar_deleted, LV_EVENT_DELETE, NULL);

    time_label = lv_label_create(bar);
    lv_obj_set_style_text_font(time_label, &ui_font_zh_16, 0);
    lv_obj_set_style_text_color(time_label, lv_color_white(), 0);
    lv_label_set_text(time_label, "00:00");
    lv_obj_align(time_label, LV_ALIGN_LEFT_MID, 96, 0);

    wifi = lv_label_create(bar);
    render_wifi();
    lv_obj_align(wifi, LV_ALIGN_RIGHT_MID, -132, 0);
    battery = lv_label_create(bar);
    render_battery();
    lv_obj_align(battery, LV_ALIGN_RIGHT_MID, -96, 0);
}

void ui_status_bar_set_wifi_connected(bool connected)
{
    lv_subject_t *subject = ui_status_bar_wifi_subject();
    if (lv_subject_get_int(subject) == connected) return;
    lv_subject_set_int(subject, connected);
    if (wifi != NULL) render_wifi();
}

lv_subject_t *ui_status_bar_wifi_subject(void)
{
    static bool initialized;
    if (!initialized) {
        lv_subject_init_int(&wifi_connected, false);
        initialized = true;
    }
    return &wifi_connected;
}

void ui_status_bar_set_battery_level(UI_STATUS_BATTERY_LEVEL_T level)
{
    if ((unsigned)level > UI_STATUS_BATTERY_EXTERNAL || battery_level == level) return;
    battery_level = level;
    if (battery != NULL && !battery_charging) render_battery();
}

void ui_status_bar_set_battery_charging(bool charging)
{
    if (battery_charging == charging) return;
    battery_charging = charging;
    if (battery != NULL) render_battery();
}

void ui_status_bar_hide(void)
{
    if (bar != NULL) lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
}

void ui_status_bar_set_time(uint8_t hour, uint8_t minute)
{
    if (time_label == NULL || hour > 23U || minute > 59U) return;
    lv_label_set_text_fmt(time_label, "%02u:%02u", (unsigned)hour, (unsigned)minute);
}
