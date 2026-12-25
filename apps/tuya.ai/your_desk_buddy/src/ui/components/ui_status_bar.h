/** @brief Shared top-layer status bar. All calls require the LVGL task/lock. */
#ifndef UI_STATUS_BAR_H
#define UI_STATUS_BAR_H

#include "lvgl.h"

typedef enum {
    UI_STATUS_BATTERY_LOW,
    UI_STATUS_BATTERY_QUARTER,
    UI_STATUS_BATTERY_HALF,
    UI_STATUS_BATTERY_FULL,
    UI_STATUS_BATTERY_EXTERNAL,
} UI_STATUS_BATTERY_LEVEL_T;

void ui_status_bar_show(void);
void ui_status_bar_hide(void);
void ui_status_bar_set_time(uint8_t hour, uint8_t minute);
void ui_status_bar_set_wifi_connected(bool connected);
lv_subject_t *ui_status_bar_wifi_subject(void);
void ui_status_bar_set_battery_level(UI_STATUS_BATTERY_LEVEL_T level);
void ui_status_bar_set_battery_charging(bool charging);

#endif
