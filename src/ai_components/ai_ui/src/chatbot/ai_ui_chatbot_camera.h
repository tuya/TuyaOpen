/**
 * @file ai_ui_chatbot_camera.h
 * @brief Local camera preview for the Chatbot UI.
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#ifndef AI_UI_CHATBOT_CAMERA_H
#define AI_UI_CHATBOT_CAMERA_H

#include "lvgl.h"

/* Called with the display lock held, after the original Chatbot widgets. */
void ai_ui_chatbot_camera_init(lv_obj_t *screen);

#endif
