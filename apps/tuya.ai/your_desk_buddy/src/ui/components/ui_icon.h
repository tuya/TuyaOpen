#ifndef UI_ICON_H
#define UI_ICON_H

#include "home_assets.h"

static inline void ui_icon_set(lv_obj_t *label, UI_ICON_ID_T id)
{
    const UI_ICON_GLYPH_T *glyph = &ui_icon_glyphs[id];
    lv_obj_set_style_text_font(label, glyph->font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(glyph->rgb), 0);
    lv_label_set_text_static(label, glyph->text);
}

static inline lv_obj_t *ui_icon_create(lv_obj_t *parent, UI_ICON_ID_T id)
{
    lv_obj_t *label = lv_label_create(parent);
    ui_icon_set(label, id);
    return label;
}

#endif
