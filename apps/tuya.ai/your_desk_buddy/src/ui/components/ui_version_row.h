#ifndef UI_VERSION_ROW_H
#define UI_VERSION_ROW_H

#include "home_assets.h"

static inline lv_obj_t *ui_version_row_create(lv_obj_t *parent, lv_obj_t **heading, lv_obj_t **version)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(row, 8, 0);
    *heading = lv_label_create(row);
    lv_obj_set_style_text_font(*heading, &ui_font_zh_32, 0);
    *version = lv_label_create(row);
    lv_obj_set_style_text_font(*version, &ui_font_zh_26, 0);
    /* Flex aligns the boxes. Compensate for the different font descents. */
    lv_obj_set_style_translate_y(*version, ui_font_zh_26.base_line - ui_font_zh_32.base_line, 0);
    lv_obj_set_style_max_width(*version, 144, 0);
    lv_obj_set_height(*version, lv_font_get_line_height(&ui_font_zh_26));
    lv_label_set_long_mode(*version, LV_LABEL_LONG_CLIP);
    return row;
}

#endif
