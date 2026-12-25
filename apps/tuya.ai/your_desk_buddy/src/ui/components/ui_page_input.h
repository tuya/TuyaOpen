/** @brief Encoder ownership and return gestures shared by Setting subpages. */
#ifndef UI_PAGE_INPUT_H
#define UI_PAGE_INPUT_H
#include "lvgl.h"

typedef struct {
    lv_group_t *group;
} UI_PAGE_INPUT_T;

void ui_page_input_reset_for_navigation(void);
void ui_page_input_init(UI_PAGE_INPUT_T *input);
void ui_page_input_activate(UI_PAGE_INPUT_T *input, bool editing);
void ui_page_input_deactivate(UI_PAGE_INPUT_T *input);
void ui_page_input_destroy(UI_PAGE_INPUT_T *input);
/* Creates a standalone LVGL screen for a page. */
lv_obj_t *ui_page_create_root(void);
/* The gesture starts on the page background and is evaluated on release. */
void ui_page_add_settings_swipe(lv_obj_t *object, lv_dir_t direction);
#endif
