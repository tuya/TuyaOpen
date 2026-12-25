/** @brief Setting menu. All calls require the LVGL task or display lock. */
#ifndef UI_SETTINGS_H
#define UI_SETTINGS_H

#include "tuya_cloud_types.h"
#include "lvgl.h"

#define UI_SETTINGS_LAYOUT_RING 1
#define UI_SETTINGS_LAYOUT_SCROLL 2
#ifndef UI_SETTINGS_LAYOUT
#define UI_SETTINGS_LAYOUT UI_SETTINGS_LAYOUT_RING
#endif
#ifndef UI_SETTINGS_RING_ANIMATION
#define UI_SETTINGS_RING_ANIMATION 1
#endif
#ifndef UI_SETTINGS_ROLLER_ROWS
#define UI_SETTINGS_ROLLER_ROWS 3
#endif

typedef enum {
    UI_SETTINGS_BACK,
    UI_SETTINGS_TAKE_PHOTO,
    UI_SETTINGS_VOLUME,
    UI_SETTINGS_BRIGHTNESS,
    UI_SETTINGS_NET,
    UI_SETTINGS_OTA,
    UI_SETTINGS_COUNT,
} UI_SETTINGS_ACTION_T;

typedef void (*UI_SETTINGS_ACTION_CB)(UI_SETTINGS_ACTION_T action);

lv_obj_t *ui_settings_show(void);
void ui_settings_hide(void);
void ui_settings_set_action_cb(UI_SETTINGS_ACTION_CB callback);

#endif
