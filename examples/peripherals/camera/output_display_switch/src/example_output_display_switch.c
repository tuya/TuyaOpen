/**
 * @file example_output_display_switch.c
 * @brief No-PSRAM camera preview with button-triggered camera switching.
 *
 * The camera frame is converted one display band at a time, so no full-screen
 * framebuffer is required. The default camera is CAMERA_NAME. A press on the
 * board button closes the active camera and opens the next registered camera.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tuya_cloud_types.h"
#include "tal_api.h"
#include "tkl_output.h"
#include "board_com_api.h"
#include "tdl_button_manage.h"
#include "tdl_camera_manage.h"
#include "tdl_display_manage.h"

#define CAMERA_WIDTH                EXAMPLE_CAMERA_WIDTH
#define CAMERA_HEIGHT               EXAMPLE_CAMERA_HEIGHT
#define OUTPUT_X                    EXAMPLE_CAMERA_OUTPUT_X
#define OUTPUT_Y                    EXAMPLE_CAMERA_OUTPUT_Y
#define OUTPUT_WIDTH                EXAMPLE_CAMERA_OUTPUT_WIDTH
#define OUTPUT_HEIGHT               EXAMPLE_CAMERA_OUTPUT_HEIGHT
#define OUTPUT_BAND_LINES           EXAMPLE_CAMERA_BAND_LINES
#define SOURCE_BAND_LINES_MAX \
    ((OUTPUT_BAND_LINES * CAMERA_HEIGHT + OUTPUT_HEIGHT - 1U) / OUTPUT_HEIGHT)

#define CAMERA_SWITCH_EVENT         1U
#define CAMERA_SWITCH_SETTLE_MS     50U

#if defined(ENABLE_CAMERA_2) && (ENABLE_CAMERA_2 == 1)
#define CAMERA_COUNT                2U
static const char *sg_camera_names[CAMERA_COUNT] = {CAMERA_NAME, CAMERA_NAME_2};
#else
#define CAMERA_COUNT                1U
static const char *sg_camera_names[CAMERA_COUNT] = {CAMERA_NAME};
#endif

static TDL_DISP_HANDLE_T sg_display;
static TDL_DISP_DEV_INFO_T sg_display_info;
static TDL_CAMERA_HANDLE_T sg_camera;
static TDL_BUTTON_HANDLE sg_button;
static QUEUE_HANDLE sg_switch_queue;
static MUTEX_HANDLE sg_camera_mutex;
static TUYA_YUV422_ORDER_E sg_yuv_order = TUYA_YUV422_UYVY;
static uint8_t sg_camera_index;
static volatile bool sg_camera_active;
static uint32_t sg_frame_count;
static bool sg_render_error_logged;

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

static OPERATE_RET __render_frame(TDL_CAMERA_FRAME_T *frame)
{
    uint32_t output_y = 0U;
    OPERATE_RET rt;

    if (frame == NULL || frame->data == NULL ||
        frame->width != CAMERA_WIDTH || frame->height != CAMERA_HEIGHT ||
        frame->data_len < (uint32_t)CAMERA_WIDTH * CAMERA_HEIGHT * 2U) {
        return OPRT_INVALID_PARM;
    }

    if (!frame->is_complete) {
        return OPRT_OK;
    }

    ++sg_frame_count;
    if (sg_frame_count == 1U) {
        PR_NOTICE("%s first complete frame: %ux%u len=%u",
                  sg_camera_names[sg_camera_index], frame->width,
                  frame->height, (unsigned)frame->data_len);
    }

    while (output_y < OUTPUT_HEIGHT) {
        uint32_t source_y = (output_y * CAMERA_HEIGHT) / OUTPUT_HEIGHT;
        uint32_t source_end =
            (((output_y + OUTPUT_BAND_LINES) * CAMERA_HEIGHT + OUTPUT_HEIGHT - 1U) /
             OUTPUT_HEIGHT);
        uint32_t source_lines;
        uint32_t output_lines = OUTPUT_HEIGHT - output_y;
        TDL_DISP_FRAME_BUFF_T source_fb;
        TDL_DISP_FRAME_BUFF_T output_fb;

        if (output_lines > OUTPUT_BAND_LINES) {
            output_lines = OUTPUT_BAND_LINES;
        }

        if (source_end > CAMERA_HEIGHT) {
            source_end = CAMERA_HEIGHT;
        }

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

        rt = tdl_disp_convert_yuv422_to_fb(
            frame->data + source_y * CAMERA_WIDTH * 2U,
            CAMERA_WIDTH, (uint16_t)source_lines, &source_fb,
            sg_display_info.is_swap, TUYA_DISPLAY_ROTATION_0, sg_yuv_order);
        if (rt != OPRT_OK) {
            return rt;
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
            return rt;
        }

        output_y += output_lines;
    }

    return OPRT_OK;
}

static OPERATE_RET __camera_frame_cb(TDL_CAMERA_HANDLE_T camera,
                                     TDL_CAMERA_FRAME_T *frame)
{
    OPERATE_RET rt = OPRT_OK;

    if (!sg_camera_active) {
        return OPRT_OK;
    }

    if (tal_mutex_lock(sg_camera_mutex) != OPRT_OK) {
        return OPRT_COM_ERROR;
    }

    if (sg_camera_active && camera == sg_camera) {
        rt = __render_frame(frame);
        if (rt != OPRT_OK && !sg_render_error_logged) {
            sg_render_error_logged = true;
            PR_ERR("render %s failed: %d", sg_camera_names[sg_camera_index], rt);
        }
    }

    tal_mutex_unlock(sg_camera_mutex);
    return rt;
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
        PR_ERR("invalid display ROI %ux%u at (%u,%u) for %ux%u fmt=%d",
               OUTPUT_WIDTH, OUTPUT_HEIGHT, OUTPUT_X, OUTPUT_Y,
               sg_display_info.width, sg_display_info.height,
               sg_display_info.fmt);
        return OPRT_INVALID_PARM;
    }

    rt = tdl_disp_dev_open(sg_display);
    if (rt != OPRT_OK) {
        return rt;
    }

    (void)tdl_disp_set_brightness(sg_display, 100U);
    __display_clear_black();

    PR_NOTICE("display ROI %ux%u at (%u,%u), band=%u",
              OUTPUT_WIDTH, OUTPUT_HEIGHT, OUTPUT_X, OUTPUT_Y,
              OUTPUT_BAND_LINES);
    return OPRT_OK;
}

static OPERATE_RET __camera_open(uint8_t camera_index)
{
    TDL_CAMERA_DEV_INFO_T info = {0};
    TDL_CAMERA_CFG_T cfg = {0};
    TDL_CAMERA_HANDLE_T camera;
    OPERATE_RET rt;

    if (camera_index >= CAMERA_COUNT) {
        return OPRT_INVALID_PARM;
    }

    camera = tdl_camera_find_dev((char *)sg_camera_names[camera_index]);
    if (camera == NULL) {
        PR_ERR("camera %s not found", sg_camera_names[camera_index]);
        return OPRT_NOT_FOUND;
    }

    rt = tdl_camera_dev_get_info(camera, &info);
    if (rt != OPRT_OK) {
        return rt;
    }

    cfg.fps = EXAMPLE_CAMERA_FPS;
    cfg.width = CAMERA_WIDTH;
    cfg.height = CAMERA_HEIGHT;
    cfg.out_fmt = TDL_CAMERA_FMT_YUV422;
    cfg.get_frame_cb = __camera_frame_cb;

    rt = tdl_camera_dev_open(camera, &cfg);
    if (rt != OPRT_OK) {
        PR_ERR("open camera %s failed: %d", sg_camera_names[camera_index], rt);
        return rt;
    }

    sg_camera = camera;
    sg_yuv_order = info.yuv_order;
    sg_frame_count = 0U;
    sg_render_error_logged = false;

    PR_NOTICE("camera %s opened: %ux%u @ %u fps",
              sg_camera_names[camera_index], CAMERA_WIDTH, CAMERA_HEIGHT,
              EXAMPLE_CAMERA_FPS);
    return OPRT_OK;
}

static void __close_camera(void)
{
    if (sg_camera != NULL) {
        (void)tdl_camera_dev_close(sg_camera);
        sg_camera = NULL;
    }
}

static OPERATE_RET __camera_switch_next(void)
{
    uint8_t previous_index = sg_camera_index;
    uint8_t next_index = (uint8_t)((sg_camera_index + 1U) % CAMERA_COUNT);
    OPERATE_RET rt;

    if (CAMERA_COUNT < 2U) {
        return OPRT_NOT_SUPPORTED;
    }

    PR_NOTICE("switching camera: %s -> %s",
              sg_camera_names[previous_index], sg_camera_names[next_index]);

    sg_camera_active = false;

    if (tal_mutex_lock(sg_camera_mutex) != OPRT_OK) {
        sg_camera_active = true;
        return OPRT_COM_ERROR;
    }

    __close_camera();
    __display_clear_black();
    tal_system_sleep(CAMERA_SWITCH_SETTLE_MS);

    rt = __camera_open(next_index);
    if (rt == OPRT_OK) {
        sg_camera_index = next_index;
        sg_camera_active = true;
    } else {
        PR_WARN("switch to %s failed, restoring %s",
                sg_camera_names[next_index], sg_camera_names[previous_index]);
        tal_system_sleep(CAMERA_SWITCH_SETTLE_MS);
        rt = __camera_open(previous_index);
        if (rt == OPRT_OK) {
            sg_camera_active = true;
        }
    }

    tal_mutex_unlock(sg_camera_mutex);
    return rt;
}

#if defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1)
static void __button_event_cb(char *name, TDL_BUTTON_TOUCH_EVENT_E event,
                              void *arg)
{
    uint8_t switch_event = CAMERA_SWITCH_EVENT;

    (void)name;
    (void)arg;

    if (event == TDL_BUTTON_PRESS_DOWN) {
        (void)tal_queue_post(sg_switch_queue, &switch_event, 0U);
    }
}

static OPERATE_RET __button_init(void)
{
    TDL_BUTTON_CFG_T button_cfg = {0};
    OPERATE_RET rt;

    button_cfg.long_start_valid_time = 3000U;
    button_cfg.long_keep_timer = 100U;
    button_cfg.button_debounce_time = 30U;

    rt = tdl_button_create(BUTTON_NAME, &button_cfg, &sg_button);
    if (rt != OPRT_OK) {
        return rt;
    }

    tdl_button_event_register(sg_button, TDL_BUTTON_PRESS_DOWN, __button_event_cb);
    PR_NOTICE("camera switch button ready: %s", BUTTON_NAME);
    return OPRT_OK;
}
#endif

void user_main(void)
{
    OPERATE_RET rt;
    uint8_t event;

    tal_log_init(TAL_LOG_LEVEL_NOTICE, 2048, (TAL_LOG_OUTPUT_CB)tkl_log_output);

    TUYA_CALL_ERR_LOG(tal_queue_create_init(&sg_switch_queue, sizeof(uint8_t), 1));
    TUYA_CALL_ERR_LOG(tal_mutex_create_init(&sg_camera_mutex));

    TUYA_CALL_ERR_LOG(board_register_hardware());

    rt = __display_init();
    if (rt != OPRT_OK) {
        PR_ERR("display init failed: %d", rt);
        return;
    }

    rt = __camera_open(sg_camera_index);
    if (rt != OPRT_OK) {
        PR_ERR("default camera init failed: %d", rt);
        return;
    }
    sg_camera_active = true;

#if defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1)
    TUYA_CALL_ERR_LOG(__button_init());
#else
    PR_WARN("button support is disabled; camera will stay on %s",
            sg_camera_names[sg_camera_index]);
#endif

    while (1) {
        if (tal_queue_fetch(sg_switch_queue, &event, QUEUE_WAIT_FOREVER) != OPRT_OK) {
            continue;
        }

        if (event == CAMERA_SWITCH_EVENT) {
            (void)__camera_switch_next();
        }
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
        .thrdname = "camera_switch",
    };

    tal_thread_create_and_start(&sg_app_thread, NULL, NULL, __app_thread,
                                NULL, &cfg);
}
#endif
