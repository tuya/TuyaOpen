#pragma once

#include "lvgl.h"

typedef enum {
    UI_ANIMATION_HOME_0,
    UI_ANIMATION_HOME_1,
    UI_ANIMATION_HOME_2,
    UI_ANIMATION_HOME_3,
    UI_ANIMATION_ACCELERATE,
    UI_ANIMATION_SHAKE,
    UI_ANIMATION_TURN_LEFT,
    UI_ANIMATION_TURN_RIGHT,
    UI_ANIMATION_CHARGING,
    UI_ANIMATION_LOW_POWER,
    UI_ANIMATION_IDLE,
    UI_ANIMATION_LISTEN_SPEAK,
    UI_ANIMATION_ASR,
    UI_ANIMATION_THINK,
    UI_ANIMATION_EMPTY,
    UI_ANIMATION_BYE,
    UI_ANIMATION_COUNT
} UI_ANIMATION_ID_T;

/* LVGL task only. Delete the previous widget before requesting another one. */
void ui_animation_init(void);
lv_obj_t *ui_animation_create(lv_obj_t *parent, UI_ANIMATION_ID_T id);
