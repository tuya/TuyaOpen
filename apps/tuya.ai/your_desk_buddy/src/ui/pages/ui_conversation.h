#ifndef UI_CONVERSATION_H
#define UI_CONVERSATION_H

#include <stdbool.h>
#include "lvgl.h"

typedef enum {
    UI_CONVERSATION_STANDBY,
    UI_CONVERSATION_LISTEN,
    UI_CONVERSATION_IDENTIFY,
    UI_CONVERSATION_THINK,
    UI_CONVERSATION_SPEAK,
    UI_CONVERSATION_NOT_HEARD,
    UI_CONVERSATION_TIMEOUT,
    UI_CONVERSATION_STATE_COUNT,
} UI_CONVERSATION_STATE_T;

/* Use from the LVGL task or with the display lock held. */
void ui_conversation_start(void);
bool ui_conversation_can_record(void);
void ui_conversation_set_hold_cb(bool (*callback)(bool));
void ui_conversation_set_state(UI_CONVERSATION_STATE_T state);
lv_obj_t *ui_conversation_show(void);
void ui_conversation_hide(void);

#endif
