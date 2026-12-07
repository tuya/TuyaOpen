#ifndef UI_HOME_H
#define UI_HOME_H
#include <stdbool.h>

void ui_home_show(void);
void ui_home_hide(void);
void ui_home_toggle_face(void);
void ui_home_set_datetime(unsigned hour, unsigned minute, unsigned year,
                          unsigned month, unsigned day, unsigned weekday);
bool ui_home_activity(void);
void ui_home_tick(void);
void ui_home_set_motion(const char *label);
#endif
