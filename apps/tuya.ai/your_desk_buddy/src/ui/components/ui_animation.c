#include "ui_animation.h"
#include "conversation_animation_asset.h"
#include "lv_port_tkl_fs.h"
#include "tal_api.h"
#include "tkl_fs.h"
#include "tkl_memory.h"
#include <string.h>

#include "desk_buddy_storage.h"
#define GIF_PATH(name) "F:" DESK_BUDDY_VOLUME "/animations/" name ".gif"

static const char *const paths[UI_ANIMATION_COUNT] = {
    [UI_ANIMATION_HOME_0] = GIF_PATH("home_0"),
    [UI_ANIMATION_HOME_1] = GIF_PATH("home_1"),
    [UI_ANIMATION_HOME_2] = GIF_PATH("home_2"),
    [UI_ANIMATION_HOME_3] = GIF_PATH("home_3"),
    [UI_ANIMATION_ACCELERATE] = GIF_PATH("accelerate"),
    [UI_ANIMATION_SHAKE] = GIF_PATH("shake"),
    [UI_ANIMATION_TURN_LEFT] = GIF_PATH("turn_left"),
    [UI_ANIMATION_TURN_RIGHT] = GIF_PATH("turn_right"),
    [UI_ANIMATION_CHARGING] = GIF_PATH("charging"),
    [UI_ANIMATION_LOW_POWER] = GIF_PATH("low_power"),
    [UI_ANIMATION_IDLE] = GIF_PATH("Idle"),
    [UI_ANIMATION_LISTEN_SPEAK] = GIF_PATH("listen_and_speak"),
    [UI_ANIMATION_ASR] = GIF_PATH("ASR"),
    [UI_ANIMATION_THINK] = GIF_PATH("Think"),
    [UI_ANIMATION_EMPTY] = GIF_PATH("Empty"),
    [UI_ANIMATION_BYE] = GIF_PATH("Bye"),
};

static lv_fs_drv_t drive;
static bool mounted;
static lv_obj_t *owner;
static void *pixels;
static uint32_t capacity;
static lv_gif_profile_t profile;

void ui_animation_init(void)
{
    if (mounted) return;
    if (lv_port_tkl_stream_register(&drive, 'F') != LV_RESULT_OK &&
        lv_port_tkl_fs_register(&drive, 'F', 0) != LV_RESULT_OK) {
        PR_WARN("Cannot register animation drive F");
        return;
    }
    mounted = true;
}

static bool dimensions(const char *path, uint32_t *width, uint32_t *height)
{
    TUYA_FILE f = tkl_fopen(path + 2, "rb");
    if (!f) return false;
    uint8_t header[13];
    int n = tkl_fread(header, sizeof(header), f);
    if (tkl_fclose(f) || n != sizeof(header) || memcmp(header, "GIF89a", 6) || !(header[10] & 0x80))
        return false;
    *width = header[6] | (header[7] << 8);
    *height = header[8] | (header[9] << 8);
    return *width && *width <= 360 && *height && *height <= 360;
}

static void release_owner(lv_event_t *event)
{
    if (lv_event_get_target(event) == owner) owner = NULL;
}

static uint32_t tick_us(void)
{
    return lv_tick_get() * 1000U;
}

static lv_obj_t *create_gif(lv_obj_t *parent, const void *src, uint32_t width, uint32_t height)
{
    uint32_t stride = (width * 4U + 31U) & ~31U;
    uint32_t size = stride * height;
    if (size > capacity) {
        if (pixels) tkl_system_psram_free(pixels);
        pixels = tkl_system_psram_malloc(size);
        capacity = pixels ? size : 0;
    }
    lv_draw_buf_t canvas;
    if (!pixels || lv_draw_buf_init(&canvas, width, height, LV_COLOR_FORMAT_ARGB8888,
                                    stride, pixels, capacity) != LV_RESULT_OK) return NULL;
    lv_obj_t *obj = lv_gif_create(parent);
    if (!obj) return NULL;
    profile = (lv_gif_profile_t){.clock_ticks = tick_us, .ticks_per_us = 1};
    if (lv_gif_set_draw_buf(obj, &canvas) != LV_RESULT_OK ||
        lv_gif_set_partial_refresh(obj, true, &profile) != LV_RESULT_OK) {
        lv_obj_delete(obj);
        return NULL;
    }
    lv_gif_set_src(obj, src);
    if (!profile.frames || !lv_obj_add_event_cb(obj, release_owner, LV_EVENT_DELETE, NULL)) {
        lv_obj_delete(obj);
        return NULL;
    }
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    owner = obj;
    return obj;
}

lv_obj_t *ui_animation_create(lv_obj_t *parent, UI_ANIMATION_ID_T id)
{
    if (owner || !parent || (unsigned)id >= UI_ANIMATION_COUNT) return NULL;
    if (mounted) {
        uint32_t width, height;
        const char *path = paths[id];
        if (path && dimensions(path, &width, &height)) {
            lv_obj_t *obj = create_gif(parent, path, width, height);
            if (obj) return obj;
        }
        PR_WARN("Cannot play %s, using built-in standby GIF", path);
    }
    return create_gif(parent, &ui_standby_gif, ui_standby_gif.header.w, ui_standby_gif.header.h);
}
