/* LVGL 9 streaming GIF test for a pre-populated external flash volume. */
#include "board_com_api.h"
#include "lv_port_tkl_fs.h"
#include "lv_vendor.h"
#include "tal_api.h"
#include "tkl_fs.h"
#include "tkl_memory.h"
#include "tkl_output.h"

#include "gif_catalog.h"

#define HISTORY_SIZE 128U
#define CLIP_MS 5000U

static gif_asset_t assets[GIF_LIMIT];
static uint32_t canvas_bytes;
static bool failed[GIF_LIMIT];
static THREAD_HANDLE worker;
static lv_fs_drv_t drive;
static lv_obj_t *animation;
static void *pixels;
static lv_gif_profile_t profile;
static lv_port_tkl_stream_stats_t baseline;
static uint32_t started, flush_start, wait_start;

enum { INIT, BOARD_ERROR, MOUNT_ERROR, DISPLAY_ERROR, DRIVE_ERROR, BUFFER_ERROR, GIF_ERROR, PLAYING, ASSET_ERROR };
static volatile struct {
    uint32_t state, clip, switches, checked, errors;
} playback;

typedef struct {
    uint32_t clip, elapsed_ms, frames, renders, decode_us, convert_us, flush_us, wait_us;
    uint32_t bytes, flushes, io_wait_ms, reads, heap, psram, errors;
} sample_t;
static sample_t live;
static volatile sample_t history[HISTORY_SIZE];

/* The profile API uses microseconds. The portable clock has millisecond resolution. */
static uint32_t tick_us(void)
{
    return lv_tick_get() * 1000U;
}

static void on_display(lv_event_t *event)
{
    switch (lv_event_get_code(event)) {
    case LV_EVENT_RENDER_READY:
        live.renders++;
        break;
    case LV_EVENT_FLUSH_START:
        live.bytes += lv_color_format_get_size(lv_display_get_color_format(lv_event_get_target(event))) *
                      lv_area_get_size(lv_event_get_param(event));
        live.flushes++;
        flush_start = tick_us();
        break;
    case LV_EVENT_FLUSH_FINISH:
        live.flush_us += (tick_us() - flush_start) / profile.ticks_per_us;
        break;
    case LV_EVENT_FLUSH_WAIT_START:
        wait_start = tick_us();
        break;
    case LV_EVENT_FLUSH_WAIT_FINISH:
        live.wait_us += (tick_us() - wait_start) / profile.ticks_per_us;
        break;
    default:
        break;
    }
}

static void begin_sample(void)
{
    live = (sample_t){.clip = playback.clip};
    profile.frames = profile.decode_us = profile.convert_us = profile.errors = 0;
    baseline = lv_port_tkl_stream_stats();
    started = lv_tick_get();
}

static void finish_sample(void)
{
    live.elapsed_ms = lv_tick_elaps(started);
    live.frames = profile.frames;
    live.decode_us = profile.decode_us;
    live.convert_us = profile.convert_us;
    lv_obj_delete(animation);
    animation = NULL;
    lv_port_tkl_stream_stats_t stats = lv_port_tkl_stream_stats();
    live.io_wait_ms = stats.wait_ms - baseline.wait_ms;
    live.reads = stats.submitted - baseline.submitted;
    live.heap = tal_system_get_free_heap_size();
    live.psram = tkl_system_psram_get_free_heap_size();
    live.errors = stats.errors - baseline.errors + profile.errors;
    playback.errors += live.errors;
    if (live.errors) failed[live.clip] = true;
    history[playback.switches % HISTORY_SIZE] = live;
    playback.switches++;
    unsigned fps = live.elapsed_ms ? (uint64_t)live.frames * 1000U / live.elapsed_ms : 0;
    PR_NOTICE("%s fps=%u frames=%u ms=%u prefetch_wait_ms=%u heap=%u psram=%u errors=%u",
              assets[live.clip].path, fps, (unsigned)live.frames, (unsigned)live.elapsed_ms,
              (unsigned)live.io_wait_ms, (unsigned)live.heap, (unsigned)live.psram, (unsigned)live.errors);
}

static bool play_next(unsigned first)
{
    for (unsigned i = 0; i < playback.checked; ++i) {
        unsigned index = (first + i) % playback.checked;
        if (failed[index]) continue;
        const gif_asset_t *asset = &assets[index];
        lv_draw_buf_t canvas;
        playback.clip = index;
        animation = lv_gif_create(lv_screen_active());
        if (!animation ||
            lv_draw_buf_init(&canvas, asset->width, asset->height, LV_COLOR_FORMAT_ARGB8888,
                             gif_stride(asset->width), pixels, canvas_bytes) != LV_RESULT_OK ||
            lv_gif_set_draw_buf(animation, &canvas) != LV_RESULT_OK ||
            lv_gif_set_partial_refresh(animation, true, &profile) != LV_RESULT_OK) {
            if (animation) lv_obj_delete(animation);
            animation = NULL;
            playback.state = BUFFER_ERROR;
            return false;
        }
        begin_sample();
        lv_gif_set_src(animation, asset->path);
        if (profile.frames) {
            lv_obj_center(animation);
            playback.state = PLAYING;
            return true;
        }
        PR_ERR("Skipping unreadable GIF %s", asset->path);
        lv_obj_delete(animation);
        animation = NULL;
        failed[index] = true;
        playback.errors++;
    }
    playback.state = GIF_ERROR;
    return false;
}

static void next_clip(lv_timer_t *timer)
{
    finish_sample();
    if (!play_next(playback.clip + 1U)) {
        PR_ERR("Playback stopped, state=%u", (unsigned)playback.state);
        lv_timer_pause(timer);
        return;
    }
    lv_timer_reset(timer);
}

static void run(void *arg)
{
    (void)arg;
    tal_log_init(TAL_LOG_LEVEL_DEBUG, 1024, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    if (board_register_hardware() != OPRT_OK) {
        playback.state = BOARD_ERROR;
        goto done;
    }
    if (tkl_fs_mount(GIF_ROOT, DEV_EXT_FLASH)) {
        playback.state = MOUNT_ERROR;
        goto done;
    }
    playback.checked = gif_catalog_scan(assets, &canvas_bytes);
    if (!playback.checked) {
        PR_ERR("No supported GIFs in " GIF_DIRECTORY);
        playback.state = ASSET_ERROR;
        goto done;
    }
    lv_vendor_init(DISPLAY_NAME);
    lv_display_t *display = lv_display_get_default();
    if (!display) {
        playback.state = DISPLAY_ERROR;
        goto done;
    }
    if (lv_port_tkl_stream_register(&drive, 'F') != LV_RESULT_OK) {
        playback.state = DRIVE_ERROR;
        goto done;
    }
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    pixels = tkl_system_psram_malloc(canvas_bytes);
    if (!pixels) {
        playback.state = BUFFER_ERROR;
        goto done;
    }
    profile.clock_ticks = tick_us;
    profile.ticks_per_us = 1;
    if (!play_next(0)) goto done;
    if (!lv_timer_create(next_clip, CLIP_MS, NULL)) {
        lv_obj_delete(animation);
        animation = NULL;
        playback.state = BUFFER_ERROR;
        goto done;
    }
    lv_display_add_event_cb(display, on_display, LV_EVENT_ALL, NULL);
    lv_vendor_start(5, 12288);
done:
    if (playback.state != PLAYING) {
        PR_ERR("LVGL FS startup failed, state=%u", (unsigned)playback.state);
        if (pixels) tkl_system_psram_free(pixels);
        if (playback.state > MOUNT_ERROR) tkl_fs_unmount(GIF_ROOT);
    }
    tal_thread_delete(worker);
}

void tuya_app_main(void)
{
    OPERATE_RET rt;
    THREAD_CFG_T cfg = {.stackDepth = 12288, .priority = THREAD_PRIO_1, .thrdname = "lvgl_fs"};
    TUYA_CALL_ERR_LOG(tal_thread_create_and_start(&worker, NULL, NULL, run, NULL, &cfg));
}
