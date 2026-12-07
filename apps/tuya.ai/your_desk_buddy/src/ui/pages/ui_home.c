#include <string.h>
#include "ui_home.h"
#include "components/ui_page_input.h"
#include "components/ui_status_bar.h"
#include "conversation_animation_asset.h"
#include "home_assets.h"
#include "ui_app.h"

LV_FONT_DECLARE(ui_font_sensor_20);

enum { HOME_IDLE_MS = 30000, MOTION_DISPLAY_MS = 1500 };

static lv_obj_t *home;
static lv_obj_t *animation;
static lv_obj_t *caption;
static lv_obj_t *clock_label;
static lv_obj_t *date_label;
static uint32_t last_activity;
static uint32_t effect_started;
static bool idle_showing;
static bool motion_showing;
static bool clock_face = true;
static unsigned idle_variant;

static void show_face(unsigned variant, const char *label)
{
    static const uint32_t backgrounds[] = {0x000000, 0x000000, 0x000000, 0x000000};
    bool show_clock = clock_face && !idle_showing && !motion_showing;
    if (show_clock) {
        lv_obj_remove_flag(clock_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(date_label, LV_OBJ_FLAG_HIDDEN);
        if (animation != NULL) {
            lv_obj_delete(animation);
            animation = NULL;
        }
    } else {
        lv_obj_add_flag(clock_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(date_label, LV_OBJ_FLAG_HIDDEN);
        if (animation != NULL) {
            lv_gif_restart(animation);
        } else {
            animation = lv_gif_create(home);
            if (animation != NULL) {
                lv_gif_set_src(animation, &ui_standby_gif);
                if (((lv_gif_t *)animation)->gif == NULL) {
                    lv_obj_delete(animation);
                    animation = NULL;
                } else {
                    lv_obj_remove_flag(animation, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
                    lv_obj_center(animation);
                    lv_obj_move_foreground(caption);
                }
            }
        }
    }
    lv_obj_set_style_bg_color(home, lv_color_hex(backgrounds[variant]), 0);
    lv_label_set_text_static(caption, label);
}

bool ui_home_activity(void)
{
    last_activity = lv_tick_get();
    if (!idle_showing) return false;
    idle_showing = false;
    motion_showing = false;
    show_face(0, "");
    return true;
}

void ui_home_toggle_face(void)
{
    if (home == NULL) return;
    clock_face = !clock_face;
    idle_showing = false;
    motion_showing = false;
    last_activity = lv_tick_get();
    show_face(0, "");
}

void ui_home_show(void)
{
    if (home == NULL) {
        home = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(home);
        lv_obj_set_size(home, 360, 360);
        lv_obj_center(home);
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
    }
    lv_obj_remove_flag(home, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(home);
    idle_showing = false;
    motion_showing = false;
    last_activity = lv_tick_get();
    show_face(0, "");
    ui_status_bar_show();
}

void ui_home_hide(void)
{
    if (home == NULL || lv_obj_has_flag(home, LV_OBJ_FLAG_HIDDEN)) return;
    if (animation != NULL) {
        lv_obj_delete(animation);
        animation = NULL;
    }
    lv_obj_add_flag(home, LV_OBJ_FLAG_HIDDEN);
    ui_status_bar_hide();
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

void ui_home_tick(void)
{
    if (motion_showing && lv_tick_elaps(effect_started) >= MOTION_DISPLAY_MS) {
        motion_showing = false;
        show_face(idle_showing ? idle_variant : 0, "");
    }
    if (!motion_showing && !idle_showing && lv_tick_elaps(last_activity) >= HOME_IDLE_MS) {
        idle_showing = true;
        idle_variant = lv_rand(0, 3);
        show_face(idle_variant, "");
    }
}

void ui_home_set_motion(const char *label)
{
    if (home == NULL || label[0] == '\0' || strcmp(label, "拿起") == 0) return;
    unsigned variant = strcmp(label, "加速") == 0 ? 1 : strcmp(label, "摇晃") == 0 ? 3 : 2;
    motion_showing = true;
    last_activity = effect_started = lv_tick_get();
    show_face(variant, label);
}
