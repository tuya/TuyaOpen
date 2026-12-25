#ifndef UI_OTA_PAGE_H
#define UI_OTA_PAGE_H

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

/* Call these functions from the LVGL task or with the display lock held. */
typedef enum {
    UI_OTA_IDLE, /* Check complete. The current version is the latest. */
    UI_OTA_AVAILABLE,
    UI_OTA_UPDATING,
    UI_OTA_FAILED,
    UI_OTA_CHECKING,
    UI_OTA_CHECK_FAILED,
} UI_OTA_STATE_T;

/* A zero request cancels any queued check. */
typedef void (*UI_OTA_CHECK_CB)(uint32_t request);
void ui_ota_check_complete(uint32_t request, UI_OTA_STATE_T result, const char *version);
void ui_ota_check_disconnected(void);

lv_obj_t *ui_ota_page_show(void);
void ui_ota_page_hide(void);
void ui_ota_page_set_check_cb(UI_OTA_CHECK_CB callback);
void ui_ota_set_state(UI_OTA_STATE_T state);
/* Numeric dotted versions such as 1.0.0 or v1.0.0. NULL keeps that value. */
bool ui_ota_set_versions(const char *current, const char *available);
/* Reports progress and selects the updating view. */
void ui_ota_set_progress(uint8_t progress);
uint8_t ui_ota_get_progress(void);
bool ui_ota_is_updating(void);

#endif
