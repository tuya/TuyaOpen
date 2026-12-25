/**
 * @file example_preview_compare.c
 * @brief Configurable camera preview: direct display versus LVGL canvas.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#include "tal_api.h"
#include "tkl_output.h"
#include "board_com_api.h"
#include "tdl_camera_manage.h"
#include "tdl_display_manage.h"
#include "tal_image_yuv422_to_rgb.h"
#if defined(PREVIEW_USE_LVGL) && PREVIEW_USE_LVGL
#include "lv_vendor.h"
#endif

#if defined(ENABLE_DMA2D) && ENABLE_DMA2D
#include "tal_dma2d.h"
#define RGB_ROW_ALIGN DMA2D_DST_ADDR_ALIGN
#else
#define RGB_ROW_ALIGN 4U
#endif

#define CAMERA_WIDTH  PREVIEW_CAMERA_WIDTH
#define CAMERA_HEIGHT PREVIEW_CAMERA_HEIGHT
#define OUTPUT_WIDTH  PREVIEW_OUTPUT_WIDTH
#define OUTPUT_HEIGHT PREVIEW_OUTPUT_HEIGHT
#define OUTPUT_X      sg_output_x
#define OUTPUT_Y      sg_output_y
#define OUTPUT_BYTES  (OUTPUT_WIDTH * OUTPUT_HEIGHT * 2U)

static uint16_t sg_output_x, sg_output_y;
static TDL_DISP_HANDLE_T   sg_display;
static TDL_DISP_DEV_INFO_T sg_display_info;
static uint16_t           *sg_front, *sg_back;
static uint8_t             sg_yuv_row[CAMERA_WIDTH * 2U] __attribute__((aligned(32)));
static uint16_t            sg_rgb_row[CAMERA_WIDTH] __attribute__((aligned(RGB_ROW_ALIGN)));
static SEM_HANDLE          sg_flush_sem;
static volatile uint32_t   sg_received, sg_submitted, sg_presented, sg_chunks;
static volatile uint32_t   sg_convert_ms, sg_convert_max_ms, sg_submit_ms, sg_render_ms;
#if defined(PREVIEW_USE_LVGL) && PREVIEW_USE_LVGL
static lv_obj_t *sg_canvas;
static uint32_t  sg_render_start_ms;
/* The comparison starts without wake and enables it after four 5-second windows. */
volatile uint32_t sg_wake_enabled =
#if defined(PREVIEW_WAKE_LVGL) && PREVIEW_WAKE_LVGL
    1U;
#else
    0U;
#endif
static void __display_event(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_RENDER_START) {
        sg_render_start_ms = (uint32_t)tal_system_get_millisecond();
    } else if (code == LV_EVENT_RENDER_READY) {
        ++sg_presented;
        sg_render_ms += (uint32_t)tal_system_get_millisecond() - sg_render_start_ms;
    } else if (code == LV_EVENT_FLUSH_FINISH) {
        ++sg_chunks;
    }
}
#else
static void __direct_flush_done(TDL_DISP_FRAME_BUFF_T *fb)
{
    (void)fb;
    ++sg_presented;
    tal_semaphore_post(sg_flush_sem);
}
#endif

static OPERATE_RET __convert_frame(TDL_CAMERA_FRAME_HANDLE_T frame)
{
    TDL_CAMERA_FRAME_INFO_T info;
    OPERATE_RET             rt = tdl_camera_frame_get_info(frame, &info);
    if (rt != OPRT_OK || info.width != CAMERA_WIDTH || info.height != CAMERA_HEIGHT ||
        info.fmt != TUYA_FRAME_FMT_YUV422) {
        return OPRT_INVALID_PARM;
    }
    for (uint32_t y = 0; y < OUTPUT_HEIGHT; ++y) {
        uint32_t sy = y * CAMERA_HEIGHT / OUTPUT_HEIGHT;
        rt          = tdl_camera_frame_read(frame, sy * info.stride, sg_yuv_row, sizeof(sg_yuv_row));
        if (rt != OPRT_OK)
            return rt;
        TAL_IMAGE_YUV422_TO_RGB_T conv = {
            .in_buf     = sg_yuv_row,
            .in_width   = CAMERA_WIDTH,
            .in_height  = 1,
            .out_buf    = (uint8_t *)sg_rgb_row,
            .out_width  = CAMERA_WIDTH,
            .out_height = 1,
            .in_order   = info.yuv_order,
        };
        rt = tal_image_convert_yuv422_to_rgb565(&conv);
        if (rt != OPRT_OK)
            return rt;
        for (uint32_t x = 0; x < OUTPUT_WIDTH; ++x) {
            uint16_t pixel = sg_rgb_row[x * CAMERA_WIDTH / OUTPUT_WIDTH];
#if !defined(PREVIEW_USE_LVGL) || !PREVIEW_USE_LVGL
            if (sg_display_info.is_swap)
                pixel = (uint16_t)((pixel << 8) | (pixel >> 8));
#endif
            sg_back[y * OUTPUT_WIDTH + x] = pixel;
        }
    }
    return OPRT_OK;
}

static OPERATE_RET __camera_frame(TDL_CAMERA_HANDLE_T camera, TDL_CAMERA_FRAME_HANDLE_T frame)
{
    (void)camera;
    ++sg_received;
    uint32_t    start   = (uint32_t)tal_system_get_millisecond();
    OPERATE_RET rt      = __convert_frame(frame);
    uint32_t    elapsed = (uint32_t)tal_system_get_millisecond() - start;
    sg_convert_ms += elapsed;
    if (elapsed > sg_convert_max_ms)
        sg_convert_max_ms = elapsed;
    if (rt != OPRT_OK)
        return rt;
    start = (uint32_t)tal_system_get_millisecond();
#if defined(PREVIEW_USE_LVGL) && PREVIEW_USE_LVGL
    lv_vendor_disp_lock();
    uint16_t *previous = sg_front;
    sg_front           = sg_back;
    sg_back            = previous;
    lv_canvas_set_buffer(sg_canvas, sg_front, OUTPUT_WIDTH, OUTPUT_HEIGHT, LV_COLOR_FORMAT_RGB565);
    lv_vendor_disp_unlock();
    if (sg_wake_enabled)
        lv_vendor_wake();
#else
    TDL_DISP_FRAME_BUFF_T fb = {
        .type    = DISP_FB_TP_SRAM,
        .fmt     = TUYA_PIXEL_FMT_RGB565,
        .x_start = OUTPUT_X,
        .y_start = OUTPUT_Y,
        .width   = OUTPUT_WIDTH,
        .height  = OUTPUT_HEIGHT,
        .len     = OUTPUT_BYTES,
        .frame   = (uint8_t *)sg_back,
        .free_cb = __direct_flush_done,
    };
    rt = tdl_disp_dev_flush(sg_display, &fb);
    if (rt == OPRT_OK)
        rt = tal_semaphore_wait(sg_flush_sem, SEM_WAIT_FOREVER);
#endif
    sg_submit_ms += (uint32_t)tal_system_get_millisecond() - start;
    if (rt == OPRT_OK)
        ++sg_submitted;
    return rt;
}

static OPERATE_RET __preview_init(void)
{
    OPERATE_RET rt;
    sg_display = tdl_disp_find_dev(DISPLAY_NAME);
    if (sg_display == NULL)
        return OPRT_NOT_FOUND;
    TUYA_CALL_ERR_RETURN(tdl_disp_dev_get_info(sg_display, &sg_display_info));
    if (sg_display_info.fmt != TUYA_PIXEL_FMT_RGB565 || OUTPUT_WIDTH > sg_display_info.width || OUTPUT_HEIGHT > sg_display_info.height || (CAMERA_WIDTH & 1U)) {
        return OPRT_NOT_SUPPORTED;
    }
    int32_t x = PREVIEW_OUTPUT_X < 0 ? (sg_display_info.width - OUTPUT_WIDTH) / 2 : PREVIEW_OUTPUT_X;
    int32_t y = PREVIEW_OUTPUT_Y < 0 ? (sg_display_info.height - OUTPUT_HEIGHT) / 2 : PREVIEW_OUTPUT_Y;
    if (x + OUTPUT_WIDTH > sg_display_info.width || y + OUTPUT_HEIGHT > sg_display_info.height) return OPRT_INVALID_PARM;
    sg_output_x = (uint16_t)x;
    sg_output_y = (uint16_t)y;
    sg_front = tal_malloc(OUTPUT_BYTES);
    sg_back  = tal_malloc(OUTPUT_BYTES);
    if (sg_front == NULL || sg_back == NULL) {
        tal_free(sg_front); tal_free(sg_back);
        return OPRT_MALLOC_FAILED;
    }
    memset(sg_front, 0, OUTPUT_BYTES);
    memset(sg_back, 0, OUTPUT_BYTES);
#if defined(PREVIEW_USE_LVGL) && PREVIEW_USE_LVGL
    lv_vendor_init(DISPLAY_NAME);
    if (PREVIEW_LVGL_ROTATION >= 0) {
        int rotation = PREVIEW_LVGL_ROTATION;
        if (rotation % 90 != 0) return OPRT_INVALID_PARM;
        lv_display_set_rotation(lv_display_get_default(), (lv_display_rotation_t)(rotation / 90));
    }
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    sg_canvas = lv_canvas_create(screen);
    lv_canvas_set_buffer(sg_canvas, sg_front, OUTPUT_WIDTH, OUTPUT_HEIGHT, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(sg_canvas, OUTPUT_X, OUTPUT_Y);
    lv_display_add_event_cb(lv_display_get_default(), __display_event, LV_EVENT_RENDER_START, NULL);
    lv_display_add_event_cb(lv_display_get_default(), __display_event, LV_EVENT_RENDER_READY, NULL);
    lv_display_add_event_cb(lv_display_get_default(), __display_event, LV_EVENT_FLUSH_FINISH, NULL);
    lv_vendor_start(4, 8192);
    PR_NOTICE("PREVIEW canvas, wake=%u", (unsigned)sg_wake_enabled);
#else
    TUYA_CALL_ERR_RETURN(tal_semaphore_create_init(&sg_flush_sem, 0, 1));
    TUYA_CALL_ERR_RETURN(tdl_disp_dev_open(sg_display));
    /* Clear the whole panel with a small, synchronous SRAM strip. */
    memset(sg_back, 0, OUTPUT_BYTES);
    uint32_t clear_lines = OUTPUT_BYTES / ((uint32_t)sg_display_info.width * 2U);
    if (clear_lines == 0U) return OPRT_BUFFER_NOT_ENOUGH;
    for (uint32_t y = 0; y < sg_display_info.height; y += clear_lines) {
        uint32_t lines = sg_display_info.height - y;
        if (lines > clear_lines) lines = clear_lines;
        TDL_DISP_FRAME_BUFF_T fb = {
            .type=DISP_FB_TP_SRAM, .fmt=TUYA_PIXEL_FMT_RGB565,
            .width=sg_display_info.width, .height=lines, .y_start=y,
            .len=(uint32_t)sg_display_info.width*lines*2U,
            .frame=(uint8_t *)sg_back, .free_cb=__direct_flush_done,
        };
        TUYA_CALL_ERR_RETURN(tdl_disp_dev_flush(sg_display, &fb));
        TUYA_CALL_ERR_RETURN(tal_semaphore_wait(sg_flush_sem, SEM_WAIT_FOREVER));
    }
    sg_presented = 0;
    PR_NOTICE("PREVIEW direct");
#endif
    TDL_CAMERA_HANDLE_T camera = tdl_camera_find_dev(PREVIEW_CAMERA_NAME);
    if (camera == NULL)
        return OPRT_NOT_FOUND;
    TDL_CAMERA_CFG_T cfg = {
        .fps                 = PREVIEW_CAMERA_FPS,
        .width               = CAMERA_WIDTH,
        .height              = CAMERA_HEIGHT,
        .out_fmt             = TDL_CAMERA_FMT_YUV422,
        .get_frame_handle_cb = __camera_frame,
    };
    return tdl_camera_dev_open(camera, &cfg);
}

void user_main(void)
{
    tal_log_init(TAL_LOG_LEVEL_NOTICE, 4096, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    tal_sw_timer_init();
    tal_workq_init();
    board_register_hardware();
    OPERATE_RET rt = __preview_init();
    if (rt != OPRT_OK) {
        PR_ERR("preview init failed: %d", rt);
        return;
    }
    uint32_t prev_in = 0, prev_out = 0, prev_presented = 0, prev_convert = 0, prev_submit = 0, prev_render = 0,
             prev_chunks = 0;
    uint32_t windows     = 0;
    while (1) {
        tal_system_sleep(5000);
        uint32_t in = sg_received, out = sg_submitted, shown = sg_presented, convert = sg_convert_ms;
        uint32_t submit = sg_submit_ms, render = sg_render_ms, chunks = sg_chunks;
        PR_NOTICE(
            "PREVIEW/5s in=%u submit=%u render=%u chunks=%u convert_ms=%u submit_ms=%u render_ms=%u convert_max_ms=%u",
            (unsigned)(in - prev_in), (unsigned)(out - prev_out), (unsigned)(shown - prev_presented),
            (unsigned)(chunks - prev_chunks), (unsigned)(convert - prev_convert), (unsigned)(submit - prev_submit),
            (unsigned)(render - prev_render), (unsigned)sg_convert_max_ms);
        prev_in        = in;
        prev_out       = out;
        prev_presented = shown;
        prev_convert   = convert;
        prev_submit    = submit;
        prev_render    = render;
        prev_chunks    = chunks;
        ++windows;
#if defined(PREVIEW_COMPARE_SEQUENCE) && PREVIEW_COMPARE_SEQUENCE
        if (windows == 4U && sg_wake_enabled == 0U) {
            sg_wake_enabled = 1U;
            PR_NOTICE("PREVIEW comparison: enabled per-frame LVGL wake after 20 seconds");
        }
        if (windows == 8U || windows == 12U) {
            lv_display_rotation_t rotation = windows == 8U ? (lv_display_rotation_t)(PREVIEW_COMPARE_ROTATION / 90) : LV_DISPLAY_ROTATION_0;
            lv_vendor_disp_lock();
            lv_display_set_rotation(lv_display_get_default(), rotation);
            lv_vendor_disp_unlock();
            lv_vendor_wake();
            PR_NOTICE("PREVIEW comparison: software rotation=%u, wake=1", windows == 8U ? (unsigned)PREVIEW_COMPARE_ROTATION : 0U);
        }
#endif
    }
}
#if OPERATING_SYSTEM == SYSTEM_LINUX
int main(void)
{
    user_main();
    return 0;
}
#else
static void __app_task(void *arg)
{
    (void)arg;
    user_main();
}
void tuya_app_main(void)
{
    THREAD_HANDLE thread;
    THREAD_CFG_T  cfg = {.stackDepth = 8192, .priority = THREAD_PRIO_1, .thrdname = "preview_compare"};
    tal_thread_create_and_start(&thread, NULL, NULL, __app_task, NULL, &cfg);
}
#endif
