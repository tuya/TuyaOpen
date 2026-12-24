/* LVGL 9 streaming GIF test for a pre-populated external flash volume. */
#include "board_com_api.h"
#include "lv_port_tkl_fs.h"
#include "lv_vendor.h"
#include "tal_api.h"
#include "tkl_fs.h"
#include "tkl_memory.h"
#include "tkl_output.h"

#define CANVAS_BYTES (224U * 4U * 189U)
#define HISTORY_SIZE 128U
#define CYCLES (*(volatile uint32_t *)0xe0001004)
extern uint32_t SystemCoreClock;

typedef struct {
    const char *path;
    uint32_t bytes;
    uint16_t width, height;
} asset_t;

/* 20261223 manifest order adjusted to measure the five reference clips first.
 * The last entry is a static image, checked at startup only. */
static const asset_t assets[] = {
    {"F:/extflash/animations/home_0.gif", 658707, 224, 189},
    {"F:/extflash/animations/charging.gif", 1062759, 224, 189},
    {"F:/extflash/animations/home_1.gif", 447799, 222, 133},
    {"F:/extflash/animations/home_2.gif", 476139, 224, 189},
    {"F:/extflash/animations/home_3.gif", 546005, 224, 189},
    {"F:/extflash/animations/accelerate.gif", 1894086, 224, 189},
    {"F:/extflash/animations/shake.gif", 588187, 224, 189},
    {"F:/extflash/animations/turn_left.gif", 1546075, 224, 189},
    {"F:/extflash/animations/turn_right.gif", 1702009, 224, 189},
    {"F:/extflash/animations/full_battery.gif", 1435301, 224, 189},
    {"F:/extflash/animations/low_power.gif", 1347568, 224, 189},
    {"F:/extflash/animations/Idle.gif", 768246, 224, 189},
    {"F:/extflash/animations/listen_and_speak.gif", 454912, 213, 111},
    {"F:/extflash/animations/ASR.gif", 845334, 224, 189},
    {"F:/extflash/animations/Think.gif", 811717, 224, 189},
    {"F:/extflash/animations/Empty.gif", 1106120, 224, 189},
    {"F:/extflash/animations/Bye.gif", 1355672, 224, 189},
    {"F:/extflash/animations/load.gif", 948188, 224, 189},
    {"F:/extflash/animations/no_signal.gif", 1593469, 224, 189},
    {"F:/extflash/animations/wifi_scan.gif", 1113475, 224, 189},
    {"F:/extflash/animations/shut_up.gif", 1407383, 224, 189},
    {"F:/extflash/animations/power0.gif", 5642, 228, 56},
    {"F:/extflash/animations/power.gif", 5954, 228, 60},
    {"F:/extflash/images/null_photo.bin", 34512, 115, 75},
};
#define CLIPS (sizeof(assets) / sizeof(assets[0]) - 1U)

static THREAD_HANDLE worker;
static lv_fs_drv_t drive;
static lv_obj_t *animation;
static void *pixels;
static lv_gif_profile_t profile;
static lv_port_tkl_stream_stats_t baseline;
static uint32_t started, flush_start, wait_start, warmup_frames;
static bool warming;

enum { INIT, BOARD_ERROR, MOUNT_ERROR, DISPLAY_ERROR, DRIVE_ERROR, BUFFER_ERROR, GIF_ERROR, PLAYING, ASSET_ERROR };
static volatile struct {
    uint32_t state, clip, switches, checked, errors;
} playback;

typedef struct {
    uint32_t clip, elapsed_ms, frames, renders, decode_us, convert_us, flush_us, wait_us;
    uint32_t bytes, flushes, io_wait_ms, reads, heap, psram, errors, total_frames;
} sample_t;
static sample_t live;
static volatile sample_t history[HISTORY_SIZE];

static uint32_t cycles(void)
{
    return CYCLES;
}

static void on_display(lv_event_t *event)
{
    switch (lv_event_get_code(event)) {
    case LV_EVENT_RENDER_READY:
        live.renders++;
        break;
    case LV_EVENT_FLUSH_START:
        live.bytes += 2U * lv_area_get_size(lv_event_get_param(event));
        live.flushes++;
        flush_start = cycles();
        break;
    case LV_EVENT_FLUSH_FINISH:
        live.flush_us += (cycles() - flush_start) / profile.ticks_per_us;
        break;
    case LV_EVENT_FLUSH_WAIT_START:
        wait_start = cycles();
        break;
    case LV_EVENT_FLUSH_WAIT_FINISH:
        live.wait_us += (cycles() - wait_start) / profile.ticks_per_us;
        break;
    default:
        break;
    }
}

static void begin_sample(void)
{
    live = (sample_t){.clip = playback.clip};
    profile.frames = profile.decode_us = profile.convert_us = 0;
    baseline = lv_port_tkl_stream_stats();
    started = lv_tick_get();
}

static void finish_sample(void)
{
    live.elapsed_ms = lv_tick_elaps(started);
    live.frames = profile.frames;
    live.total_frames = warmup_frames + profile.frames;
    live.decode_us = profile.decode_us;
    live.convert_us = profile.convert_us;
    lv_obj_delete(animation);
    animation = NULL;
    lv_port_tkl_stream_stats_t stats = lv_port_tkl_stream_stats();
    live.io_wait_ms = stats.wait_ms - baseline.wait_ms;
    live.reads = stats.submitted - baseline.submitted;
    live.heap = tal_system_get_free_heap_size();
    live.psram = tkl_system_psram_get_free_heap_size();
    playback.errors = stats.errors + profile.errors;
    live.errors = playback.errors;
    history[playback.switches % HISTORY_SIZE] = live;
    playback.switches++;
    PR_NOTICE("%s frames=%u ms=%u errors=%u", assets[live.clip].path, (unsigned)live.frames,
              (unsigned)live.elapsed_ms, (unsigned)live.errors);
}

static bool play(unsigned index)
{
    const asset_t *asset = &assets[index];
    lv_draw_buf_t canvas;
    uint32_t stride = (asset->width * 4U + 31U) & ~31U;
    playback.clip = index;
    animation = lv_gif_create(lv_screen_active());
    if (!animation ||
        lv_draw_buf_init(&canvas, asset->width, asset->height, LV_COLOR_FORMAT_ARGB8888, stride, pixels,
                         CANVAS_BYTES) != LV_RESULT_OK ||
        lv_gif_set_draw_buf(animation, &canvas) != LV_RESULT_OK ||
        lv_gif_set_partial_refresh(animation, true, &profile) != LV_RESULT_OK) {
        playback.state = BUFFER_ERROR;
        return false;
    }
    warmup_frames = 0;
    begin_sample();
    lv_gif_set_src(animation, asset->path);
    if (!((lv_gif_t *)animation)->gif || !profile.frames) {
        playback.state = GIF_ERROR;
        return false;
    }
    lv_obj_center(animation);
    playback.state = PLAYING;
    return true;
}

static void next_clip(lv_timer_t *timer)
{
    /* One complete pass, followed by four rapid switching passes. */
    if (warming) {
        warming = false;
        warmup_frames = profile.frames;
        begin_sample();
        lv_timer_set_period(timer, 12000);
    } else {
        finish_sample();
        if (playback.errors || !play(playback.switches % CLIPS)) {
            if (playback.errors) playback.state = GIF_ERROR;
            lv_timer_pause(timer);
            return;
        }
        bool rapid = (playback.switches / CLIPS) % 5U != 0;
        warming = !rapid && playback.clip < 5;
        lv_timer_set_period(timer, rapid ? 1200 : warming ? 1000 : playback.clip >= CLIPS - 2 ? 3500 : 11500);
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
    if (tkl_fs_mount("/extflash", DEV_EXT_FLASH)) {
        playback.state = MOUNT_ERROR;
        goto done;
    }
    for (unsigned i = 0; i <= CLIPS; ++i) {
        if (tkl_fgetsize(assets[i].path + 2) != (int32_t)assets[i].bytes) {
            playback.state = ASSET_ERROR;
            goto done;
        }
        playback.checked++;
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
    pixels = tkl_system_psram_malloc(CANVAS_BYTES);
    if (!pixels) {
        playback.state = BUFFER_ERROR;
        goto done;
    }
    /* Cortex-M7 cycle counter. Measure short intervals to tolerate wrap. */
    *(volatile uint32_t *)0xe000edfc |= 1U << 24;
    *(volatile uint32_t *)0xe0001000 |= 1U;
    profile.clock_ticks = cycles;
    profile.ticks_per_us = SystemCoreClock / 1000000U;
    lv_display_add_event_cb(display, on_display, LV_EVENT_ALL, NULL);
    if (!play(0)) goto done;
    warming = true;
    lv_timer_create(next_clip, 1000, NULL);
    lv_vendor_start(5, 12288);
done:
    if (playback.state != PLAYING) PR_ERR("LVGL FS startup failed, state=%u", (unsigned)playback.state);
    tal_thread_delete(worker);
}

void tuya_app_main(void)
{
    OPERATE_RET rt;
    THREAD_CFG_T cfg = {.stackDepth = 12288, .priority = THREAD_PRIO_1, .thrdname = "lvgl_fs"};
    TUYA_CALL_ERR_LOG(tal_thread_create_and_start(&worker, NULL, NULL, run, NULL, &cfg));
}
