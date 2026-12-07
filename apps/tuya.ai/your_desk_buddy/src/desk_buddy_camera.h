/**
 * @file desk_buddy_camera.h
 * @brief Desk Buddy camera application interface.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef DESK_BUDDY_CAMERA_H
#define DESK_BUDDY_CAMERA_H

#include "ai_user_event.h"
#include "lvgl.h"
#include "tuya_cloud_types.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    DESK_BUDDY_CAMERA_ACTION_CAPTURE,
    DESK_BUDDY_CAMERA_ACTION_ROTATE,
} DESK_BUDDY_CAMERA_ACTION_T;

typedef struct {
    void (*preview)(const lv_image_dsc_t *image);
    void (*message)(const char *text);
    void (*append_message)(const char *text, size_t length);
    void (*photo_saved)(void);
    void (*connector_changed)(unsigned connector);
} DESK_BUDDY_CAMERA_UI_CB_T;

#ifdef ENABLE_DESK_BUDDY_CAMERA
void desk_buddy_camera_set_ui_callbacks(const DESK_BUDDY_CAMERA_UI_CB_T *callbacks);
OPERATE_RET desk_buddy_camera_init(void);
void desk_buddy_camera_poll(void);
void desk_buddy_camera_set_online(bool online);
void desk_buddy_camera_chat_event(const AI_NOTIFY_EVENT_T *event);
void desk_buddy_camera_set_page_visible(bool visible);
void desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_T action);
#endif

#ifdef __cplusplus
}
#endif

#endif /* DESK_BUDDY_CAMERA_H */
