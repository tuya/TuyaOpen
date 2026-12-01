/**
 * @file example_output_display_roi.c
 * @brief Low-memory camera-to-display preview using ROI bands.
 *
 * A YUV422 camera frame is converted one source band at a time, nearest-neighbor
 * scaled into a small RGB565 output band, and flushed directly to a display ROI.
 * The example does not allocate a full-screen framebuffer.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tuya_cloud_types.h"
#include "tal_api.h"
#include "tkl_output.h"
#include "tkl_memory.h"
#include "board_com_api.h"
#include "tdl_camera_manage.h"
#include "tdl_display_manage.h"
#if defined(EXAMPLE_CAMERA_SWITCH) && (EXAMPLE_CAMERA_SWITCH == 1)
#include "tdl_button_manage.h"
#endif

#define CAMERA_WIDTH                EXAMPLE_CAMERA_WIDTH
#define CAMERA_HEIGHT               EXAMPLE_CAMERA_HEIGHT
#define OUTPUT_X                    EXAMPLE_CAMERA_OUTPUT_X
#define OUTPUT_Y                    EXAMPLE_CAMERA_OUTPUT_Y
#define OUTPUT_WIDTH                EXAMPLE_CAMERA_OUTPUT_WIDTH
#define OUTPUT_HEIGHT               EXAMPLE_CAMERA_OUTPUT_HEIGHT
#define OUTPUT_BAND_LINES           EXAMPLE_CAMERA_BAND_LINES
#define SOURCE_BAND_LINES_MAX \
    ((OUTPUT_BAND_LINES * CAMERA_HEIGHT + OUTPUT_HEIGHT - 1U) / OUTPUT_HEIGHT)

static TDL_DISP_HANDLE_T sg_display;
static TDL_DISP_DEV_INFO_T sg_display_info;
static TDL_CAMERA_HANDLE_T sg_camera;
static TUYA_YUV422_ORDER_E sg_yuv_order = TUYA_YUV422_UYVY;
static uint32_t sg_frame_count;
static MUTEX_HANDLE sg_preview_mutex;
static bool sg_camera_open;
#if defined(EXAMPLE_CAMERA_SWITCH) && (EXAMPLE_CAMERA_SWITCH == 1)
static TDL_BUTTON_HANDLE sg_button;
static uint32_t sg_switch_requests;
#endif
volatile int32_t g_display_open_rt = 0x7FFFFFFF;
volatile int32_t g_camera_open_rt = 0x7FFFFFFF;
volatile uint32_t g_camera_frame_cb_calls;
volatile uint32_t g_camera_last_frame_len;

static uint8_t sg_yuv_band[CAMERA_WIDTH * SOURCE_BAND_LINES_MAX * 2U] __attribute__((aligned(32)));
static uint8_t sg_source_band[CAMERA_WIDTH * SOURCE_BAND_LINES_MAX * 2U]
    __attribute__((aligned(32)));
static uint8_t sg_output_band[OUTPUT_WIDTH * OUTPUT_BAND_LINES * 2U]
    __attribute__((aligned(32)));

static void __display_clear_black(void)
{
    uint32_t bytes_per_line = sg_display_info.width * 2U;
    uint32_t lines = sizeof(sg_output_band) / bytes_per_line;

    if (lines == 0U) {
        PR_WARN("output band is smaller than one display line");
        return;
    }

    memset(sg_output_band, 0, sizeof(sg_output_band));

    for (uint32_t y = 0U; y < sg_display_info.height; y += lines) {
        uint32_t current_lines = sg_display_info.height - y;
        TDL_DISP_FRAME_BUFF_T fb = {
            .type = DISP_FB_TP_SRAM,
            .fmt = TUYA_PIXEL_FMT_RGB565,
            .x_start = 0U,
            .y_start = (uint16_t)y,
            .width = sg_display_info.width,
            .height = (uint16_t)(current_lines > lines ? lines : current_lines),
            .len = bytes_per_line * (current_lines > lines ? lines : current_lines),
            .frame = sg_output_band,
        };

        if (tdl_disp_dev_flush(sg_display, &fb) != OPRT_OK) {
            return;
        }
    }
}

static void __scale_band(const uint16_t *source, uint16_t *output,
                         uint32_t source_y, uint32_t output_y,
                         uint32_t output_lines)
{
    for (uint32_t row = 0U; row < output_lines; ++row) {
        uint32_t source_row = ((output_y + row) * CAMERA_HEIGHT) / OUTPUT_HEIGHT;
        source_row -= source_y;

        for (uint32_t col = 0U; col < OUTPUT_WIDTH; ++col) {
            uint32_t source_col = (col * CAMERA_WIDTH) / OUTPUT_WIDTH;
            output[row * OUTPUT_WIDTH + col] =
                source[source_row * CAMERA_WIDTH + source_col];
        }
    }
}

static OPERATE_RET __camera_render_frame(TDL_CAMERA_HANDLE_T camera,
                                     TDL_CAMERA_FRAME_T *frame)
{
    uint32_t output_y = 0U;
    uint8_t y_min = 0xFFU;
    uint8_t y_max = 0U;
    uint32_t y_sum = 0U;
    uint32_t y_count = 0U;
    uint32_t frame_start_ms;
    uint32_t frame_interval_ms = 0U;
    static uint32_t last_frame_ms;

    (void)camera;
    ++g_camera_frame_cb_calls;
    g_camera_last_frame_len = frame != NULL ? frame->data_len : 0U;

    if (frame == NULL || frame->data == NULL ||
        frame->width != CAMERA_WIDTH || frame->height != CAMERA_HEIGHT ||
        frame->data_len < (uint32_t)CAMERA_WIDTH * CAMERA_HEIGHT * 2U) {
        return OPRT_INVALID_PARM;
    }

    if (!frame->is_complete) {
        return OPRT_OK;
    }

    frame_start_ms = (uint32_t)tal_system_get_millisecond();
    if (last_frame_ms != 0U) {
        frame_interval_ms = frame_start_ms - last_frame_ms;
    }
    last_frame_ms = frame_start_ms;

    ++sg_frame_count;
    if (sg_frame_count <= 3U) {
        for (uint32_t y = 0U; y < CAMERA_HEIGHT; ++y) {
            if (tkl_system_memcpy(sg_yuv_band, frame->data + y * CAMERA_WIDTH * 2U, CAMERA_WIDTH * 2U) == NULL) {
                return OPRT_COM_ERROR;
            }
            const uint8_t *row = sg_yuv_band;
            for (uint32_t x = 0U; x < CAMERA_WIDTH; x += 2U) {
                uint8_t luma = row[x * 2U];
                y_min = luma < y_min ? luma : y_min;
                y_max = luma > y_max ? luma : y_max;
                y_sum += luma;
                ++y_count;
            }
        }
        PR_NOTICE("frame %u raw Y min=%u max=%u mean=%u order=%d swap=%d",
                  (unsigned)sg_frame_count, y_min, y_max,
                  y_count ? (unsigned)(y_sum / y_count) : 0U,
                  sg_yuv_order, sg_display_info.is_swap);
    }

    while (output_y < OUTPUT_HEIGHT) {
        uint32_t output_lines = OUTPUT_HEIGHT - output_y;
        uint32_t source_y;
        uint32_t source_end;
        uint32_t source_lines;
        TDL_DISP_FRAME_BUFF_T source_fb;
        TDL_DISP_FRAME_BUFF_T output_fb;
        OPERATE_RET rt;

        if (output_lines > OUTPUT_BAND_LINES) {
            output_lines = OUTPUT_BAND_LINES;
        }

        source_y = (output_y * CAMERA_HEIGHT) / OUTPUT_HEIGHT;
        source_end = ((output_y + output_lines) * CAMERA_HEIGHT +
                      OUTPUT_HEIGHT - 1U) / OUTPUT_HEIGHT;
        source_lines = source_end - source_y;
        if (source_lines == 0U || source_lines > SOURCE_BAND_LINES_MAX) {
            return OPRT_INVALID_PARM;
        }

        source_fb = (TDL_DISP_FRAME_BUFF_T){
            .type = DISP_FB_TP_SRAM,
            .fmt = TUYA_PIXEL_FMT_RGB565,
            .width = CAMERA_WIDTH,
            .height = (uint16_t)source_lines,
            .len = CAMERA_WIDTH * source_lines * 2U,
            .frame = sg_source_band,
        };

        if (tkl_system_memcpy(sg_yuv_band, frame->data + source_y * CAMERA_WIDTH * 2U,
                              CAMERA_WIDTH * source_lines * 2U) == NULL) {
            return OPRT_COM_ERROR;
        }
        rt = tdl_disp_convert_yuv422_to_fb(sg_yuv_band, CAMERA_WIDTH, (uint16_t)source_lines, &source_fb,
                                           sg_display_info.is_swap, TUYA_DISPLAY_ROTATION_0, sg_yuv_order);
        if (rt != OPRT_OK) {
            return rt;
        }

        if (sg_frame_count <= 3U && output_y == 0U) {
            const uint16_t *pixels = (const uint16_t *)source_fb.frame;
            uint32_t rgb_min = 0xFFFFU;
            uint32_t rgb_max = 0U;
            uint32_t white = 0U;
            for (uint32_t i = 0U; i < CAMERA_WIDTH * source_lines; ++i) {
                uint16_t pixel = pixels[i];
                rgb_min = pixel < rgb_min ? pixel : rgb_min;
                rgb_max = pixel > rgb_max ? pixel : rgb_max;
                white += pixel == 0xFFFFU;
            }
            PR_NOTICE("frame %u RGB565 min=0x%04X max=0x%04X white=%u/%u",
                      (unsigned)sg_frame_count, (unsigned)rgb_min,
                      (unsigned)rgb_max, (unsigned)white,
                      (unsigned)(CAMERA_WIDTH * source_lines));
        }

        __scale_band((const uint16_t *)source_fb.frame,
                     (uint16_t *)sg_output_band,
                     source_y, output_y, output_lines);

        output_fb = (TDL_DISP_FRAME_BUFF_T){
            .type = DISP_FB_TP_SRAM,
            .fmt = TUYA_PIXEL_FMT_RGB565,
            .x_start = OUTPUT_X,
            .y_start = (uint16_t)(OUTPUT_Y + output_y),
            .width = OUTPUT_WIDTH,
            .height = (uint16_t)output_lines,
            .len = OUTPUT_WIDTH * output_lines * 2U,
            .frame = sg_output_band,
        };
        rt = tdl_disp_dev_flush(sg_display, &output_fb);
        if (rt != OPRT_OK) {
            PR_ERR("roi flush failed: %d", rt);
            return rt;
        }

        output_y += output_lines;
    }

    if (sg_frame_count <= 5U || (sg_frame_count % 30U) == 0U) {
        PR_NOTICE("frame %u interval=%ums callback=%ums",
                  (unsigned)sg_frame_count, (unsigned)frame_interval_ms,
                  (unsigned)((uint32_t)tal_system_get_millisecond() - frame_start_ms));
    }

    return OPRT_OK;
}

static OPERATE_RET __display_init(void)
{
    OPERATE_RET rt;

    sg_display = tdl_disp_find_dev(DISPLAY_NAME);
    if (sg_display == NULL) {
        PR_ERR("display %s not found", DISPLAY_NAME);
        return OPRT_NOT_FOUND;
    }

    rt = tdl_disp_dev_get_info(sg_display, &sg_display_info);
    if (rt != OPRT_OK) {
        return rt;
    }

    if (sg_display_info.fmt != TUYA_PIXEL_FMT_RGB565 ||
        OUTPUT_X + OUTPUT_WIDTH > sg_display_info.width ||
        OUTPUT_Y + OUTPUT_HEIGHT > sg_display_info.height) {
        PR_ERR("invalid display ROI %ux%u at (%u,%u) for %ux%u %d",
               OUTPUT_WIDTH, OUTPUT_HEIGHT, OUTPUT_X, OUTPUT_Y,
               sg_display_info.width, sg_display_info.height,
               sg_display_info.fmt);
        return OPRT_INVALID_PARM;
    }

    rt = tdl_disp_dev_open(sg_display);
    g_display_open_rt = rt;
    if (rt != OPRT_OK) {
        return rt;
    }

    (void)tdl_disp_set_brightness(sg_display, 100U);
    __display_clear_black();

    PR_NOTICE("display ROI %ux%u at (%u,%u), band %u lines",
              OUTPUT_WIDTH, OUTPUT_HEIGHT, OUTPUT_X, OUTPUT_Y,
              OUTPUT_BAND_LINES);
    return OPRT_OK;
}

static OPERATE_RET __camera_frame_cb(TDL_CAMERA_HANDLE_T camera, TDL_CAMERA_FRAME_T *frame)
{
    OPERATE_RET rt = OPRT_OK;

    tal_mutex_lock(sg_preview_mutex);
    if (sg_camera_open && camera == sg_camera) {
        rt = __camera_render_frame(camera, frame);
    }
    tal_mutex_unlock(sg_preview_mutex);
    return rt;
}

/* Called by the application task, serialized with the display callback. */
static OPERATE_RET __camera_init(char *name)
{
    TDL_CAMERA_DEV_INFO_T info = {0};
    TDL_CAMERA_CFG_T cfg = {0};
    OPERATE_RET rt;

    if (sg_camera_open) {
        rt = tdl_camera_dev_close(sg_camera);
        if (rt != OPRT_OK) {
            PR_ERR("camera close failed: %d", rt);
            return rt;
        }
        sg_camera_open = false;
    }
    __display_clear_black();
    sg_camera = tdl_camera_find_dev(name);
    if (sg_camera == NULL) {
        PR_ERR("camera %s not found", name);
        return OPRT_NOT_FOUND;
    }

    rt = tdl_camera_dev_get_info(sg_camera, &info);
    if (rt != OPRT_OK) {
        return rt;
    }
    sg_yuv_order = info.yuv_order;

    cfg.fps = EXAMPLE_CAMERA_FPS;
    cfg.width = CAMERA_WIDTH;
    cfg.height = CAMERA_HEIGHT;
    cfg.out_fmt = TDL_CAMERA_FMT_YUV422;
    cfg.get_frame_cb = __camera_frame_cb;

    rt = tdl_camera_dev_open(sg_camera, &cfg);
    g_camera_open_rt = rt;
    if (rt == OPRT_OK) {
        sg_frame_count = 0U;
        sg_camera_open = true;
        PR_NOTICE("camera %s opened at %ux%u @ %u fps",
                  name, CAMERA_WIDTH, CAMERA_HEIGHT, EXAMPLE_CAMERA_FPS);
    }

    return rt;
}

#if defined(EXAMPLE_CAMERA_SWITCH) && (EXAMPLE_CAMERA_SWITCH == 1)
static void __camera_button_cb(char *name, TDL_BUTTON_TOUCH_EVENT_E event, void *arg)
{
    (void)name;
    (void)arg;
    if (event == TDL_BUTTON_PRESS_DOWN) {
        TAL_ENTER_CRITICAL();
        ++sg_switch_requests;
        TAL_EXIT_CRITICAL();
    }
}

static OPERATE_RET __camera_button_init(void)
{
    TDL_BUTTON_CFG_T cfg = {
        .long_start_valid_time = 3000,
        .long_keep_timer = 1000,
        .button_debounce_time = 50,
        .button_repeat_valid_count = 2,
        .button_repeat_valid_time = 500,
    };
    OPERATE_RET rt = tdl_button_create(BUTTON_NAME, &cfg, &sg_button);
    if (rt == OPRT_OK) {
        tdl_button_event_register(sg_button, TDL_BUTTON_PRESS_DOWN, __camera_button_cb);
        PR_NOTICE("press %s to switch %s / %s", BUTTON_NAME,
                  EXAMPLE_CAMERA_NAME, EXAMPLE_CAMERA_SECOND_NAME);
    }
    return rt;
}
#endif

void user_main(void)
{
    OPERATE_RET rt;
#if defined(EXAMPLE_CAMERA_SWITCH) && (EXAMPLE_CAMERA_SWITCH == 1)
    bool second_camera = false;
#endif

    tal_log_init(TAL_LOG_LEVEL_DEBUG, 4096, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    board_register_hardware();

    rt = __display_init();
    if (rt != OPRT_OK) {
        PR_ERR("display init failed: %d", rt);
        return;
    }

    rt = tal_mutex_create_init(&sg_preview_mutex);
    if (rt != OPRT_OK) {
        PR_ERR("preview mutex init failed: %d", rt);
        return;
    }
#if defined(EXAMPLE_CAMERA_SWITCH) && (EXAMPLE_CAMERA_SWITCH == 1)
    rt = __camera_button_init();
    if (rt != OPRT_OK) {
        PR_ERR("camera button init failed: %d", rt);
        return;
    }
#endif
    tal_mutex_lock(sg_preview_mutex);
    rt = __camera_init(EXAMPLE_CAMERA_NAME);
    tal_mutex_unlock(sg_preview_mutex);
    if (rt != OPRT_OK) {
        PR_ERR("camera init failed: %d", rt);
    }

    while (1) {
#if defined(EXAMPLE_CAMERA_SWITCH) && (EXAMPLE_CAMERA_SWITCH == 1)
        TAL_ENTER_CRITICAL();
        bool switch_camera = sg_switch_requests != 0U;
        if (switch_camera) {
            --sg_switch_requests;
        }
        TAL_EXIT_CRITICAL();
        if (switch_camera) {
            second_camera = !second_camera;
            char *name = second_camera ? EXAMPLE_CAMERA_SECOND_NAME : EXAMPLE_CAMERA_NAME;
            tal_mutex_lock(sg_preview_mutex);
            rt = __camera_init(name);
            tal_mutex_unlock(sg_preview_mutex);
            if (rt != OPRT_OK) {
                PR_ERR("switch to %s failed: %d; press again to switch", name, rt);
            }
        }
#endif
        tal_system_sleep(20U);
    }
}

#if OPERATING_SYSTEM == SYSTEM_LINUX
void main(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    user_main();
    while (1) {
        tal_system_sleep(500U);
    }
}
#else
static THREAD_HANDLE sg_app_thread;

static void __app_thread(void *arg)
{
    (void)arg;

    user_main();
    tal_thread_delete(sg_app_thread);
    sg_app_thread = NULL;
}

void tuya_app_main(void)
{
    THREAD_CFG_T cfg = {
        .stackDepth = 1024 * 4,
        .priority = THREAD_PRIO_1,
        .thrdname = "camera_roi",
    };

    tal_thread_create_and_start(&sg_app_thread, NULL, NULL, __app_thread,
                                NULL, &cfg);
}
#endif
