#ifndef UI_NET_CONFIG_H
#define UI_NET_CONFIG_H
#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    UI_NET_CONFIG_PAIRING,
    UI_NET_CONFIG_SUCCESS,
    UI_NET_CONFIG_NEW_VERSION,
    UI_NET_CONFIG_FAILED,
    UI_NET_CONFIG_QR,
    UI_NET_CONFIG_TIMEOUT,
} UI_NET_CONFIG_STATE_T;

/* Invoke on the LVGL task or under the display lock. */
void ui_net_config_set_url(const char *url);
void ui_net_config_start(void);
bool ui_net_config_waiting(void);
void ui_net_config_connected(void);
void ui_net_config_set_state(UI_NET_CONFIG_STATE_T state);
void ui_net_config_set_progress(uint8_t percent);
/* Numeric dotted version with optional v prefix. Copies the input on success. */
bool ui_net_config_set_version(const char *version);
lv_obj_t *ui_net_config_show(void);
void ui_net_config_hide(void);

#endif
