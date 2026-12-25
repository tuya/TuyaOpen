#ifndef UI_HOLD_ICON_H
#define UI_HOLD_ICON_H

#include "lvgl.h"

typedef enum { UI_HOLD_SETTINGS, UI_HOLD_HOME, UI_HOLD_BACK, UI_HOLD_POWER } UI_HOLD_ICON_T;

lv_obj_t *ui_hold_icon_create(lv_obj_t *parent);
void ui_hold_icon_set(lv_obj_t *icon, UI_HOLD_ICON_T kind);

#endif
