#ifndef UI_NETWORK_H
#define UI_NETWORK_H
#include "lvgl.h"

void ui_network_set_unbind_cb(void (*callback)(void));
bool ui_network_can_auto_exit(void);
lv_obj_t *ui_network_show(void);
void ui_network_hide(void);

#endif
