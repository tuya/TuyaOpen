/**
 * @file ui_app.h
 * @brief UI entry point, called once after LVGL initialization with its lock held.
 */
#ifndef UI_APP_H
#define UI_APP_H

#include "tuya_cloud_types.h"
#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>

void ui_app_start(void);
typedef enum {
    UI_APP_HOME, UI_APP_SETTINGS,
    UI_APP_TAKEPHOTO, UI_APP_GAME,
    UI_APP_VOLUME, UI_APP_BRIGHTNESS,
    UI_APP_NET, UI_APP_OTA, UI_APP_NET_CONFIG, UI_APP_CONVERSATION, UI_APP_ALBUM,
    UI_APP_ENCODER_SOUND, UI_APP_ENCODER_TONE, UI_APP_PAGE_COUNT,
} UI_APP_PAGE_T;
/* Navigation is queued until the current LVGL input callback has returned. */
void ui_app_show_page(UI_APP_PAGE_T page);
UI_APP_PAGE_T ui_app_get_page(void);
bool ui_app_is_ready(void);
void ui_app_show_home(void);
void ui_app_idle_return_home(void);
void ui_app_show_settings(void);
/* Selects OTA immediately, or after the boot animation when it is still active. */
void ui_app_show_ota(void);
UI_APP_PAGE_T ui_app_photo_return_page(void);
void ui_app_swipe(lv_dir_t direction);
uint32_t ui_app_get_heartbeat(void);
uint32_t ui_app_get_stack_min(void);

#endif
