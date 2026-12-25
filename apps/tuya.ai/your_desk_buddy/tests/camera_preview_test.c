/* Host test for the application camera task. No SDK, hardware or LVGL runtime required. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define ENABLE_DESK_BUDDY_CAMERA 1
#define COMP_AI_VIDEO_WIDTH 320
#define COMP_AI_VIDEO_HEIGHT 240
#define CAMERA_NAME "CN3"
#define CAMERA_NAME_2 "CN4"
#define PR_NOTICE(...) ((void)0)
#define PR_WARN(...) ((void)0)
#define TUYA_CALL_ERR_RETURN(call) do { if ((rt = (call)) != 0) return rt; } while (0)
#define tal_mutex_create_init(lock) (*(lock) = &clock_ms, 0)
#define tal_mutex_lock(lock) 0
#define tal_mutex_unlock(lock) ((void)0)
#define tal_mutex_release(lock) ((void)0)
#define tal_system_get_millisecond() clock_ms
#define tal_malloc(size) (no_memory ? NULL : malloc(size))
#define tal_free free
#define ai_video_set_yuv_frame_flush_cb(cb) (flush = (cb), 0)
#define ai_video_set_device(name) (device = (name), 0)
#define ai_video_init() (++opens, init_error)
#define ai_video_start() (++starts, 0)
#define ai_video_stop() (++stops, 0)
#define ai_video_deinit() (++closes, 0)
#define ai_ui_camera_crop_rgb565_stride(video, dst, w, h, stride) ((void)(video), render(dst, w, h, stride))
#define tdl_camera_frame_get_info(frame, info) (*(info) = *(frame), 0)
#define ai_picture_save_to_album(...) (++saved, 0)
#define ai_video_photo_release(image) (++released)

typedef int OPERATE_RET;
typedef void *MUTEX_HANDLE;
typedef struct {
    struct { int magic, cf, w, h, stride; } header;
    size_t data_size;
    const uint8_t *data;
} lv_image_dsc_t;
typedef struct { int fmt, width, height, stride; } TDL_CAMERA_FRAME_INFO_T, *TDL_CAMERA_FRAME_HANDLE_T;
typedef struct { TDL_CAMERA_FRAME_HANDLE_T frame; int width, height; } AI_UI_VIDEO_T;
typedef struct { int type; const void *data; } AI_NOTIFY_EVENT_T;
typedef struct { const char *data; size_t datalen; } AI_NOTIFY_TEXT_T;
typedef struct { void *data; size_t len; } AI_VIDEO_IMAGE_T;
enum { OPRT_OK, OPRT_MALLOC_FAILED, LV_IMAGE_HEADER_MAGIC, LV_COLOR_FORMAT_RGB565, TUYA_FRAME_FMT_YUV422,
       AI_USER_EVT_TEXT_STREAM_START, AI_USER_EVT_TEXT_STREAM_DATA, AI_USER_EVT_TEXT_STREAM_STOP,
       AI_USER_EVT_TEXT_STREAM_ABORT };

static uint32_t clock_ms = UINT32_MAX - 1000U;
static unsigned opens, starts, stops, closes, saved, released;
static int init_error;
static bool no_memory, rotate_during_capture;
static const char *device, *notice;
static const lv_image_dsc_t *displayed;
static void (*flush)(TDL_CAMERA_FRAME_HANDLE_T);
typedef enum { TDL_CAMERA_PHOTO_MIRROR_X, TDL_CAMERA_PHOTO_ROTATE_90_CW } TDL_CAMERA_PHOTO_TRANSFORM_E;
static int ai_video_get_jpeg_frame_ex(AI_VIDEO_IMAGE_T *image, TDL_CAMERA_PHOTO_TRANSFORM_E transform);

static int psram_live, fail_slot;
static bool fail_publish, queue_during_publish;
static unsigned char pattern;

static void *tkl_system_psram_malloc(size_t size)
{
#if ENABLE_DMA2D
    assert((size == 81920 + 31 || size == 76800 + 31) && psram_live < 2);
#else
    assert((size == 79360 || size == 76800) && psram_live < 2);
#endif
    if (fail_slot == psram_live + 1) return NULL;
    ++psram_live;
    return malloc(size);
}

static void tkl_system_psram_free(void *p)
{
    assert(p && psram_live > 0 && !displayed);
    --psram_live;
    free(p);
}

static int render(uint16_t *dst, unsigned w, unsigned h, unsigned stride)
{
    assert(!strcmp(device, "CN4") ? (w == 160 && h == 240) : (w == 248 && h == 160));
#if ENABLE_DMA2D
    assert(((uintptr_t)dst & 31U) == 0 && stride == (w == 248 ? 512 : 320));
#else
    assert(stride == w * 2);
#endif
    ++pattern;
    memset(dst, 0xA5, stride * h);
    for (unsigned y = 0; y < h; ++y) {
        memset((uint8_t *)dst + stride * y, pattern, w * 2U);
    }
    return 0;
}

#include "../src/desk_buddy_camera.c"

static int ai_video_get_jpeg_frame_ex(AI_VIDEO_IMAGE_T *image, TDL_CAMERA_PHOTO_TRANSFORM_E transform)
{
    assert(transform == (!strcmp(device, "CN4") ? TDL_CAMERA_PHOTO_ROTATE_90_CW : TDL_CAMERA_PHOTO_MIRROR_X));
    if (rotate_during_capture) desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_ROTATE);
    return OPRT_OK;
}

static bool show(unsigned session, const lv_image_dsc_t *image, const void *source, uint32_t stride, bool rotate_cw)
{
    assert(!image || desk_buddy_camera_session_current(session));
    if (image) {
        assert(rotate_cw == !strcmp(device, "CN4"));
        int width = rotate_cw ? 240 : 248;
        assert(image->header.w == width && image->header.h == 160);
        assert(image->header.stride == width * 2 && image->data_size == width * 320U);
        assert(psram_live == 2 && source == preview[preview_inflight]);
        assert((const void *)image->data != preview[0] && (const void *)image->data != preview[1]);
        if (fail_publish) return false;
        unsigned char value = pattern;
        if (queue_during_publish) {
            TDL_CAMERA_FRAME_INFO_T next = {TUYA_FRAME_FMT_YUV422, 320, 240, 640};
            clock_ms += 100;
            flush(&next);
            assert(preview_latest >= 0 && preview_latest != preview_inflight);
        }
        unsigned row_bytes = rotate_cw ? 320 : width * 2U;
        for (unsigned y = 0; y < image->data_size / row_bytes; ++y) {
            memcpy((uint8_t *)image->data + y * row_bytes, (const uint8_t *)source + y * stride, row_bytes);
        }
        assert(image->data[0] == value && image->data[image->data_size - 1] == value);
    }
    displayed = image;
    return true;
}

static void notify(unsigned session, const char *text)
{
    assert(desk_buddy_camera_session_current(session));
    notice = text;
}

static void advance(unsigned ms)
{
    clock_ms += ms;
    desk_buddy_camera_poll();
}

static void frame(void)
{
    TDL_CAMERA_FRAME_INFO_T info = {TUYA_FRAME_FMT_YUV422, 320, 240, 640};
    clock_ms += 100;
    flush(&info);
    desk_buddy_camera_poll();
    assert(displayed);
}

int main(void)
{
    DESK_BUDDY_CAMERA_UI_CB_T ui = {.preview = show, .message = notify};
    desk_buddy_camera_set_ui_callbacks(&ui);
    assert(desk_buddy_camera_init() == OPRT_OK);
    desk_buddy_camera_set_page_visible(true);
    advance(0);
    assert(opens == 1 && strcmp(device, "CN4") == 0);
    advance(1999); /* Includes a tick counter wrap. */
    assert(!closes);
    advance(1);
    assert(closes == 1);
    desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_CAPTURE); /* During recovery. */
    advance(1);
    advance(2000);
    advance(6000);
    assert(opens == 2 && closes == 2 && !strcmp(notice, "摄像头无画面"));

    desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_CAPTURE);
    advance(1);
    frame();
    advance(1499);
    assert(displayed && !saved);
    advance(1);
    assert(!displayed && closes == 3);
    advance(1);
    queue_during_publish = true;
    frame();
    assert(displayed->data[0] != pattern);
    queue_during_publish = false;
    advance(1);
    assert(displayed->data[0] == pattern);
    fail_publish = true;
    uint32_t progress = last_progress_at;
    frame();
    assert(last_progress_at == progress && preview_inflight == -1);
    fail_publish = false;
    for (int i = 0; i <= 50; ++i) frame();
    advance(1500);
    advance(1);
    assert(opens == 5); /* Restored one retry after five stable seconds. */
    frame();

    unsigned old = atomic_load(&generation);
    desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_CAPTURE);
    desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_ROTATE);
    desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_ROTATE);
    advance(1);
    assert(!desk_buddy_camera_session_current(old) && !displayed && stops == 1);
    frame();
    assert(!saved);
    rotate_during_capture = true;
    desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_CAPTURE);
    advance(1);
    assert(!saved && released == 1);
    advance(1);
    assert(!displayed && !strcmp(device, "CN3"));
    frame();
    rotate_during_capture = false;
    desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_CAPTURE);
    advance(1);
    assert(saved == 1 && released == 2);
    advance(1500);
    unsigned before = starts;
    desk_buddy_camera_set_page_visible(false);
    advance(1);
    advance(9000);
    assert(starts == before && !displayed && psram_live == 0);

    init_error = -1;
    desk_buddy_camera_set_page_visible(true);
    before = opens;
    for (int i = 0; i < 5; ++i) advance(1);
    assert(opens == before + 2 && !strcmp(notice, "摄像头打开失败"));
    init_error = 0;
    no_memory = true;
    desk_buddy_camera_handle_action(DESK_BUDDY_CAMERA_ACTION_CAPTURE);
    advance(1);
    advance(1);
    assert(opens == before + 3 && !strcmp(notice, "预览内存不足"));
    no_memory = false;
    for (fail_slot = 1; fail_slot <= 2; ++fail_slot) {
        assert(!prepare_preview_buffers());
        assert(!display.data && !preview[0] && !preview[1] && !psram_live);
    }
    return 0;
}
