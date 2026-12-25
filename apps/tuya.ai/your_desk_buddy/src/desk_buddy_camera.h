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

enum { DESK_BUDDY_PREVIEW_HEIGHT = 160 };

typedef struct {
    /* Copy source into the display buffer under the UI lock. NULL image detaches it. */
    bool (*preview)(unsigned session, const lv_image_dsc_t *image, const void *source, uint32_t stride, bool rotate_cw);
    void (*message)(unsigned session, const char *text);
    void (*append_message)(unsigned session, const char *text, size_t length);
    void (*photo_saved)(void);
    void (*connector_changed)(unsigned connector);
} DESK_BUDDY_CAMERA_UI_CB_T;

#ifdef ENABLE_DESK_BUDDY_CAMERA
void desk_buddy_camera_set_ui_callbacks(const DESK_BUDDY_CAMERA_UI_CB_T *callbacks);
OPERATE_RET desk_buddy_camera_init(void);
void desk_buddy_camera_poll(void);
/* Recheck after acquiring the display lock. */
bool desk_buddy_camera_session_current(unsigned session);
void desk_buddy_camera_set_online(bool online);
void desk_buddy_camera_chat_event(const AI_NOTIFY_EVENT_T *event);
/* Page and action APIs publish desired state only. They must not open, stop,
 * or clean up the camera synchronously; desk_buddy_camera_poll() owns those
 * transitions. */
void desk_buddy_camera_set_page_visible(bool visible);
void desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_T action);
#endif

#ifdef __cplusplus
}
#endif

#endif /* DESK_BUDDY_CAMERA_H */
