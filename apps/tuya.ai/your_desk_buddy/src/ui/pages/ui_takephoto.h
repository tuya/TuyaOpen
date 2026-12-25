/** @brief TakePhoto page and camera integration hooks. */
#ifndef UI_TAKEPHOTO_H
#define UI_TAKEPHOTO_H
#include "lvgl.h"

typedef enum { UI_TAKEPHOTO_CAPTURE, UI_TAKEPHOTO_ROTATE } UI_TAKEPHOTO_ACTION_T;
typedef void (*UI_TAKEPHOTO_ACTION_CB)(UI_TAKEPHOTO_ACTION_T action);

typedef enum {
    UI_TAKEPHOTO_FLASH_OFF,
    UI_TAKEPHOTO_FLASH_AUTO,
    UI_TAKEPHOTO_FLASH_ON,
} UI_TAKEPHOTO_FLASH_T;

lv_obj_t *ui_takephoto_show(void);
void ui_takephoto_hide(void);
void ui_takephoto_poll(void);
void ui_takephoto_photo_saved(void);
void ui_takephoto_set_message(const char *message);
void ui_takephoto_append_message(const char *message, size_t length);
/* Descriptor/pixels must stay valid until cleared or replaced, even while hidden. */
void ui_takephoto_set_preview(const lv_image_dsc_t *image);
void ui_takephoto_set_action_cb(UI_TAKEPHOTO_ACTION_CB callback);
void ui_takephoto_set_visible_cb(void (*callback)(bool visible));
void ui_takephoto_set_flash_output(void (*output)(bool on));
UI_TAKEPHOTO_FLASH_T ui_takephoto_get_flash_mode(void);
#endif
