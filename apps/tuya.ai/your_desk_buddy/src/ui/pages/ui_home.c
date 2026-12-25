#include <string.h>
#include "ui_home.h"
#include "components/ui_page_input.h"
#include "components/ui_status_bar.h"
#include "components/ui_animation.h"
#include "home_assets.h"
#include "tal_api.h"
#include "ui_app.h"

LV_FONT_DECLARE(ui_font_sensor_20);
LV_FONT_DECLARE(ui_font_vision_16);

enum { HOME_IDLE_MS = 30000, MOTION_DISPLAY_MS = 1500 };

static lv_obj_t *home;
static lv_obj_t *animation;
static lv_obj_t *caption;
static lv_obj_t *notice;
#ifdef ENABLE_DESK_BUDDY_ADC_CALIBRATION_DISPLAY
static lv_obj_t *adc_label;
#endif
static lv_obj_t *clock_label;
static lv_obj_t *date_label;
static uint32_t last_activity;
static uint32_t effect_started;
static uint32_t notice_since;
static bool idle_showing;
static bool motion_showing;
static UI_ANIMATION_ID_T idle_face = UI_ANIMATION_COUNT;
static UI_ANIMATION_ID_T current = UI_ANIMATION_COUNT;
static UI_ANIMATION_ID_T motion;
static UI_ANIMATION_ID_T power_hint = UI_ANIMATION_COUNT;
static bool power_pending, power_showing;
static uint32_t power_started;

static void show_face(const char *label)
{
    UI_ANIMATION_ID_T next = UI_ANIMATION_COUNT;
    if (motion_showing) next = motion;
    else if (power_showing) next = power_hint;
    else if (idle_showing) next = idle_face;

    if (current != next) {
        ui_home_release_animation();
        if (next != UI_ANIMATION_COUNT) {
            animation = ui_animation_create(home, next);
            if (animation) {
                current = next;
                lv_obj_center(animation);
                lv_obj_move_foreground(caption);
                lv_obj_move_foreground(notice);
#ifdef ENABLE_DESK_BUDDY_ADC_CALIBRATION_DISPLAY
                if (adc_label) lv_obj_move_foreground(adc_label);
#endif
            }
        }
    }
    if (animation) {
        lv_obj_add_flag(clock_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(date_label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(clock_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(date_label, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text_static(caption, label);
}

void ui_home_set_power_hint(bool charging, bool low)
{
    UI_ANIMATION_ID_T next = charging ? UI_ANIMATION_CHARGING :
                             low ? UI_ANIMATION_LOW_POWER : UI_ANIMATION_COUNT;
    if (next == power_hint) return;
    power_hint = next;
    power_pending = next != UI_ANIMATION_COUNT;
    if (power_showing) {
        power_showing = false;
        if (home && !lv_obj_has_flag(home, LV_OBJ_FLAG_HIDDEN)) show_face("");
    }
}

static void tick_power_hint(void)
{
    if (power_showing) {
        if (lv_tick_elaps(power_started) >= 3000U) {
            power_showing = false;
            show_face("");
        }
        return;
    }
    if (power_hint == UI_ANIMATION_COUNT || motion_showing || lv_tick_elaps(last_activity) < 2000U) return;
    uint32_t interval = power_hint == UI_ANIMATION_LOW_POWER ? 60000U : 120000U;
    if (!power_pending && lv_tick_elaps(power_started) < interval) return;
    power_pending = false;
    power_started = lv_tick_get();
    power_showing = true;
    show_face("");
}

bool ui_home_activity(void)
{
    last_activity = lv_tick_get();
    if (!idle_showing && !power_showing && !motion_showing) return false;
    power_showing = false;
    idle_showing = false;
    motion_showing = false;
    show_face("");
    return true;
}

void ui_home_show_idle_face(void)
{
    if (!home || lv_obj_has_flag(home, LV_OBJ_FLAG_HIDDEN)) return;

    /* Pick uniformly from the remaining faces without retrying the previous one. */
    if (idle_face == UI_ANIMATION_COUNT) {
        idle_face = lv_rand(UI_ANIMATION_HOME_0, UI_ANIMATION_HOME_3);
    } else {
        UI_ANIMATION_ID_T next = lv_rand(UI_ANIMATION_HOME_0, UI_ANIMATION_HOME_3 - 1);
        idle_face = next >= idle_face ? next + 1 : next;
    }
    power_showing = false;
    motion_showing = false;
    idle_showing = true;
    last_activity = lv_tick_get();
    show_face("");
}

lv_obj_t *ui_home_show(void)
{
    if (home == NULL) {
        home = lv_obj_create(NULL);
        lv_obj_remove_style_all(home);
        lv_obj_set_size(home, 360, 360);
        lv_obj_center(home);
        lv_obj_set_style_bg_color(home, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(home, LV_OPA_COVER, 0);
        lv_obj_remove_flag(home, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(home, LV_OBJ_FLAG_CLICKABLE);
        ui_page_add_settings_swipe(home, LV_DIR_TOP | LV_DIR_BOTTOM | LV_DIR_LEFT | LV_DIR_RIGHT);
        clock_label = lv_label_create(home);
        lv_obj_set_style_text_font(clock_label, &ui_font_clock_bold_64, 0);
        lv_obj_set_style_text_color(clock_label, lv_color_white(), 0);
        lv_label_set_text_static(clock_label, "00:00");
        lv_obj_center(clock_label);
        date_label = lv_label_create(home);
        lv_obj_set_style_text_font(date_label, &ui_font_zh_20, 0);
        lv_obj_set_style_text_color(date_label, lv_color_hex(0x999999), 0);
        lv_label_set_text_static(date_label, "----年 --月--日");
        lv_obj_align(date_label, LV_ALIGN_CENTER, 0, 65);
        caption = lv_label_create(home);
        lv_obj_set_style_text_font(caption, &ui_font_sensor_20, 0);
        lv_obj_set_style_text_color(caption, lv_color_hex(0x5EEAD4), 0);
        lv_obj_align(caption, LV_ALIGN_BOTTOM_MID, 0, -50);
        lv_label_set_text_static(caption, "");

        notice = lv_label_create(home);
        lv_obj_set_style_text_font(notice, &ui_font_vision_16, 0);
        lv_obj_set_style_text_color(notice, lv_color_white(), 0);
        lv_obj_set_style_bg_color(notice, lv_color_hex(0x182B45), 0);
        lv_obj_set_style_bg_opa(notice, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(notice, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_all(notice, 8, 0);
        lv_obj_align(notice, LV_ALIGN_BOTTOM_MID, 0, -82);
    }
    if (notice != NULL) lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);
    notice_since = 0U;
    lv_obj_remove_flag(home, LV_OBJ_FLAG_HIDDEN);
    power_showing = false;
    idle_showing = false;
    motion_showing = false;
    last_activity = lv_tick_get();
    show_face("");
    ui_status_bar_show();
    return home;
}

void ui_home_release_animation(void)
{
    if (animation == NULL) return;
    lv_obj_delete(animation);
    animation = NULL;
    current = UI_ANIMATION_COUNT;
    if (home != NULL && !lv_obj_has_flag(home, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_remove_flag(clock_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(date_label, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_home_hide(void)
{
    if (home == NULL || lv_obj_has_flag(home, LV_OBJ_FLAG_HIDDEN)) return;
    power_showing = false;
    ui_home_release_animation();
    lv_obj_add_flag(home, LV_OBJ_FLAG_HIDDEN);
}

void ui_home_set_datetime(unsigned hour, unsigned minute, unsigned year,
                          unsigned month, unsigned day, unsigned weekday)
{
    static const char *const weekdays[] = {"日", "一", "二", "三", "四", "五", "六"};
    if (home == NULL || hour > 23U || minute > 59U || month < 1U || month > 12U ||
        day < 1U || day > 31U || weekday >= sizeof(weekdays) / sizeof(weekdays[0])) return;
    lv_label_set_text_fmt(clock_label, "%02u:%02u", hour, minute);
    lv_label_set_text_fmt(date_label, "%u年 %u月%u日 星期%s", year, month, day, weekdays[weekday]);
}

#ifdef ENABLE_DESK_BUDDY_ADC_CALIBRATION_DISPLAY
void ui_home_show_adc(const char *text)
{
    if (!home || lv_obj_has_flag(home, LV_OBJ_FLAG_HIDDEN)) return;
    if (!adc_label) {
        adc_label = lv_label_create(home);
        lv_obj_remove_flag(adc_label, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_text_font(adc_label, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(adc_label, lv_color_white(), 0);
        lv_obj_set_style_text_align(adc_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(adc_label, 1, 0);
        lv_obj_set_style_bg_color(adc_label, lv_color_hex(0x182B45), 0);
        lv_obj_set_style_bg_opa(adc_label, LV_OPA_90, 0);
        lv_obj_set_style_radius(adc_label, 10, 0);
        lv_obj_set_style_pad_all(adc_label, 5, 0);
        lv_obj_set_width(adc_label, 264);
        lv_obj_align(adc_label, LV_ALIGN_TOP_MID, 0, 63);
    }
    if (strcmp(lv_label_get_text(adc_label), text) != 0) lv_label_set_text(adc_label, text);
}
#endif

void ui_home_show_notice(const char *text)
{
    if (notice == NULL || text == NULL) return;
    notice_since = lv_tick_get();
    lv_label_set_text_static(notice, text);
    lv_obj_remove_flag(notice, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(notice);
}

void ui_home_tick(void)
{
    if (notice != NULL && notice_since != 0U && lv_tick_elaps(notice_since) >= 1800U) {
        notice_since = 0U;
        lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);
    }
    if (motion_showing && lv_tick_elaps(effect_started) >= MOTION_DISPLAY_MS) {
        motion_showing = false;
        show_face("");
    }
    tick_power_hint();
    if (!motion_showing && !power_showing && !idle_showing && lv_tick_elaps(last_activity) >= HOME_IDLE_MS) {
        ui_home_show_idle_face();
    }
}

void ui_home_set_motion(const char *label)
{
    if (!home || !label || lv_obj_has_flag(home, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_display_get_inactive_time(lv_display_get_default()) >= 300000U) return;
    if (!strcmp(label, "加速")) motion = UI_ANIMATION_ACCELERATE;
    else if (!strcmp(label, "摇晃")) motion = UI_ANIMATION_SHAKE;
    else if (!strcmp(label, "左倾")) motion = UI_ANIMATION_TURN_LEFT;
    else if (!strcmp(label, "右倾")) motion = UI_ANIMATION_TURN_RIGHT;
    else return;
    power_showing = false;
    motion_showing = true;
    last_activity = effect_started = lv_tick_get();
    show_face(label);
}
