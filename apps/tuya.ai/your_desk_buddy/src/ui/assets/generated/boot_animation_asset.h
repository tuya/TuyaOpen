/**
 * @file boot_animation_asset.h
 * @brief Generated GIF playlist. Regenerate with tools/prepare_boot_gif.py.
 */
#ifndef BOOT_ANIMATION_ASSET_H
#define BOOT_ANIMATION_ASSET_H
#include "lvgl.h"
#if LVGL_VERSION_MAJOR == 9 && LV_USE_GIF
typedef struct {
    const char *name;
    const lv_image_dsc_t *image;
    uint32_t frame_count;
    uint32_t duration_ms;
} BOOT_ANIMATION_ASSET_T;
extern const lv_image_dsc_t boot_power0_gif;
extern const lv_image_dsc_t boot_power_gif;
extern const BOOT_ANIMATION_ASSET_T boot_animation_assets[];
extern const uint32_t boot_animation_asset_count;
#endif
#endif
