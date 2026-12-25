#ifndef DESK_BUDDY_UI_H
#define DESK_BUDDY_UI_H

#include "ai_user_event.h"
#include "cJSON.h"
#include <stdint.h>

OPERATE_RET desk_buddy_ui_power_start(void);
OPERATE_RET desk_buddy_ui_init(const char *product_id, const char *uuid);
void desk_buddy_ui_set_online(bool online);
bool desk_buddy_ui_is_online(void);
void desk_buddy_ui_pairing_listen(void);
void desk_buddy_ui_pairing_token_received(void);
void desk_buddy_ui_sync_volume(void);
void desk_buddy_ui_poll_ota(void);
void desk_buddy_ui_ota_available(const cJSON *info);
void desk_buddy_ui_ota_started(const char *version);
void desk_buddy_ui_ota_progress(uint8_t progress);
void desk_buddy_ui_ota_finished(void);
void desk_buddy_ui_ota_failed(void);
void desk_buddy_ui_chat_event(const AI_NOTIFY_EVENT_T *event);
void desk_buddy_ui_set_camera_connector(unsigned connector);

#endif
