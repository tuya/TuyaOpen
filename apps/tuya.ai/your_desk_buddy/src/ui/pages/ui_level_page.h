/** @brief Setting subpages. Call from the LVGL task or with the display lock. */
#ifndef UI_LEVEL_PAGE_H
#define UI_LEVEL_PAGE_H
#include "lvgl.h"
#include <stdbool.h>

typedef enum { UI_LEVEL_VOLUME, UI_LEVEL_BRIGHTNESS, UI_LEVEL_COUNT } UI_LEVEL_KIND_T;
typedef void (*UI_LEVEL_CHANGED_CB)(UI_LEVEL_KIND_T kind, uint8_t value, bool commit);

#ifdef ENABLE_LVGL_ENCODER
typedef enum {
    /* IDs are persisted in the low seven bits of watch_enc_sfx. */
    UI_ENCODER_SOUND_RATCHET = 0,
    UI_ENCODER_SOUND_CYLINDER = 1,
    UI_ENCODER_SOUND_BEAD = 2,
    UI_ENCODER_SOUND_BUBBLEPOP = 3,
    UI_ENCODER_SOUND_COUNT,
} UI_ENCODER_SOUND_T;

void ui_level_page_set_encoder_sound(bool enabled, UI_ENCODER_SOUND_T sound);
void ui_level_page_set_encoder_sound_cb(void (*callback)(bool enabled, UI_ENCODER_SOUND_T sound));
lv_obj_t *ui_level_page_show_encoder_sound(void);
lv_obj_t *ui_level_page_show_encoder_tone(void);
void ui_level_page_hide_encoder_tone(void);
UI_ENCODER_SOUND_T ui_level_page_take_preview(void);
#endif

lv_obj_t *ui_level_page_show(UI_LEVEL_KIND_T kind);
void ui_level_page_hide(UI_LEVEL_KIND_T kind);
void ui_level_page_hide_encoder_sound(void);
void ui_level_page_set_value(UI_LEVEL_KIND_T kind, uint8_t value);
uint8_t ui_level_page_get_value(UI_LEVEL_KIND_T kind);
void ui_level_page_set_changed_cb(UI_LEVEL_CHANGED_CB callback);
#endif
