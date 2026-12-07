/**
 * @file boot_animation.h
 * @brief Centered boot animation; call with the LVGL display lock held.
 */
#ifndef BOOT_ANIMATION_H
#define BOOT_ANIMATION_H

#include <stdbool.h>

bool boot_animation_start(void (*on_finished)(void));

#endif
