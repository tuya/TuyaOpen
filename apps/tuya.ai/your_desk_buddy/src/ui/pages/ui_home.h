#ifndef UI_HOME_H
#define UI_HOME_H
#include <stdbool.h>
#include "lvgl.h"

lv_obj_t *ui_home_show(void);
void ui_home_hide(void);
void ui_home_release_animation(void);
void ui_home_show_idle_face(void);
void ui_home_set_datetime(unsigned hour, unsigned minute, unsigned year,
                          unsigned month, unsigned day, unsigned weekday);
bool ui_home_activity(void);
void ui_home_tick(void);
void ui_home_set_power_hint(bool charging, bool low);
#ifdef ENABLE_DESK_BUDDY_ADC_CALIBRATION_DISPLAY
void ui_home_show_adc(const char *text);
#endif
void ui_home_show_notice(const char *text);
void ui_home_set_motion(const char *label);
#endif
