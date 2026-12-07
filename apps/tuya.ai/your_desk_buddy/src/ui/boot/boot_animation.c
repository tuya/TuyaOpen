/**
 * @file boot_animation.c
 * @brief Play cropped power0 and power GIFs once on a white LVGL screen.
 */
#include "boot_animation.h"
#include "boot_animation_asset.h"
#include "tal_api.h"

#if LVGL_VERSION_MAJOR == 9 && LV_USE_GIF && LV_GIF_CACHE_DECODE_DATA
static lv_obj_t *boot_gif;
static void (*finished_cb)(void);
static uint32_t animation_index;

static bool boot_play_next(void);

static void boot_finished_async(void *arg)
{
    (void)arg;
    /* READY runs inside the GIF timer. Delete the widget on the next LVGL
     * iteration, after that timer has finished accessing its GIF object.
     */
    lv_obj_delete(boot_gif);
    boot_gif = NULL;
    PR_NOTICE("Boot GIF %s complete; animation memory released",
              boot_animation_assets[animation_index].name);
    ++animation_index;
    if (boot_play_next()) {
        return;
    }
    if (finished_cb != NULL) {
        finished_cb();
    }
}

static void boot_ready(lv_event_t *event)
{
    (void)event;
    if (lv_async_call(boot_finished_async, NULL) != LV_RESULT_OK) {
        PR_ERR("Cannot queue boot animation completion; retaining final frame");
    }
}

static bool boot_play_next(void)
{
    while (animation_index < boot_animation_asset_count) {
        const BOOT_ANIMATION_ASSET_T *asset = &boot_animation_assets[animation_index];
        boot_gif = lv_gif_create(lv_screen_active());
        if (boot_gif == NULL) {
            PR_ERR("Cannot allocate boot GIF widget: %s", asset->name);
            return false;
        }
        lv_gif_set_src(boot_gif, asset->image);
        if (((lv_gif_t *)boot_gif)->gif == NULL) {
            PR_ERR("Cannot decode boot GIF %s; free heap=%u", asset->name,
                   tal_system_get_free_heap_size());
            lv_obj_delete(boot_gif);
            boot_gif = NULL;
            ++animation_index;
            continue;
        }
        lv_obj_center(boot_gif);
        lv_obj_add_event_cb(boot_gif, boot_ready, LV_EVENT_READY, NULL);
        PR_NOTICE("Boot GIF %u/%u: %s %ux%u centered, %u frames, one pass (%u ms nominal)",
                  animation_index + 1U, boot_animation_asset_count, asset->name,
                  asset->image->header.w, asset->image->header.h,
                  asset->frame_count, asset->duration_ms);
        return true;
    }
    return false;
}
#endif

bool boot_animation_start(void (*on_finished)(void))
{
#if LVGL_VERSION_MAJOR == 9 && LV_USE_GIF && LV_GIF_CACHE_DECODE_DATA
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    finished_cb = on_finished;
    animation_index = 0U;
    return boot_play_next();
#else
    (void)on_finished;
    PR_WARN("Boot GIF requires LVGL v9 cached GIF decoder; starting demo directly");
    return false;
#endif
}
