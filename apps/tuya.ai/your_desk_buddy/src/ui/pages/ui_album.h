#ifndef UI_ALBUM_H
#define UI_ALBUM_H

#include <stdbool.h>
#include "lvgl.h"
#include "ai_user_event.h"

lv_obj_t *ui_album_show(void);
void ui_album_hide(void);
void ui_album_poll(void);
void ui_album_set_online(bool connected);
bool ui_album_recognition_busy(void);
bool ui_album_can_auto_exit(void);
void ui_album_chat_event(const AI_NOTIFY_EVENT_T *event);

#endif
