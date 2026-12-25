/**
 * @file frame_encode_test.c
 * @brief Production frame, encoder and ownership tests with simulated PSRAM.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 *
 * SRAM and PSRAM use separate ranges. Allocations never reuse storage.
 */
#include "tdl_camera_frame_internal.h"
#include "tal_image_jpeg_encode.h"
#include "tal_memory.h"
#include "tdl_camera_manage.c"
#include "../../tdd_camera/src/dvp/tdd_camera_dvp.c"
#include <stdint.h>
#include <string.h>
/* Single-threaded harness. */
OPERATE_RET tal_mutex_lock(MUTEX_HANDLE handle)
{
    (void)handle;
    return OPRT_OK;
}
OPERATE_RET tal_mutex_unlock(MUTEX_HANDLE handle)
{
    (void)handle;
    return OPRT_OK;
}
OPERATE_RET tal_queue_post(QUEUE_HANDLE queue, void *data, uint32_t timeout)
{
    (void)queue;
    (void)data;
    (void)timeout;
    return OPRT_COM_ERROR;
}

#define CHECK(expr)                                                                                                    \
    do {                                                                                                               \
        if (!(expr))                                                                                                   \
            return __LINE__;                                                                                           \
    } while (0)
void _fini(void) {}
int  tuya_list_empty(const P_LIST_HEAD head)
{
    return head->next == head;
}
void tuya_list_del(const P_LIST_HEAD node)
{
    node->prev->next = node->next;
    node->next->prev = node->prev;
}

void tuya_list_add(const P_LIST_HEAD node, const P_LIST_HEAD head)
{
    node->next       = head->next;
    node->prev       = head;
    head->next->prev = node;
    head->next       = node;
}
void tuya_list_add_tail(const P_LIST_HEAD node, const P_LIST_HEAD head)
{
    node->next       = head;
    node->prev       = head->prev;
    head->prev->next = node;
    head->prev       = node;
}
static uint8_t  heap[2 * 1024 * 1024] __attribute__((aligned(32)));
static uint32_t used;
static uint32_t psram_used;
static int      live;
static int      fail_after = -1;
static int      fail_read;
static int      fail_write;
uint8_t         jpeg_result[5][65536];
uint32_t        jpeg_lengths[5];
static unsigned output_index;
static void (*during_copy)(void);
static int                 lifecycle_error;
static CAMERA_DEVICE_T     test_device;
static CAMERA_FRAME_NODE_T first_node, next_node;
uint32_t                   tal_system_enter_critical(void)
{
    return 0;
}
void tal_system_exit_critical(uint32_t mask)
{
    (void)mask;
}
void tal_system_sleep(uint32_t ms)
{
    (void)ms;
}
OPERATE_RET tal_thread_is_self(const THREAD_HANDLE thread, BOOL_T *self)
{
    (void)thread;
    *self = FALSE;
    return OPRT_OK;
}
OPERATE_RET tal_log_print_secure(BOOL_T constant, const TAL_LOG_LEVEL_E level, const char *file, const int line,
                                 const char *fmt, ...)
{
    (void)constant;
    (void)level;
    (void)file;
    (void)line;
    (void)fmt;
    return OPRT_OK;
}

void *tal_malloc(size_t size)
{
    if (fail_after == 0)
        return NULL;
    if (fail_after > 0)
        --fail_after;
    size = (size + 31U) & ~31U;
    if (size > sizeof(heap) - used)
        return NULL;
    void *p = heap + used;
    used += size;
    ++live;
    return p;
}
void tal_free(void *p)
{
    if (p != NULL)
        --live;
}
void *tkl_system_psram_malloc(size_t size)
{
    if (fail_after == 0)
        return NULL;
    if (fail_after > 0)
        --fail_after;
    void *p = (void *)(uintptr_t)(0x90000000U + psram_used);
    psram_used += (size + 31U) & ~31U;
    ++live;
    return p;
}
void tkl_system_psram_free(void *p)
{
    if (p != NULL)
        --live;
}
static int is_psram(const void *p)
{
    return (uintptr_t)p >= 0x90000000U;
}
void *tkl_system_memcpy(void *dst, const void *src, size_t len)
{
    if (during_copy != NULL && is_psram(dst) && is_psram(src)) {
        void (*callback)(void) = during_copy;
        during_copy            = NULL;
        callback();
    }
    for (uint32_t i = 0; i < len; ++i) {
        const uint8_t *in  = (const uint8_t *)src + i;
        uint8_t       *out = (uint8_t *)dst + i;
        uint8_t        value;
        if (is_psram(in)) {
            uintptr_t address = (uintptr_t)in;
            uint32_t  word    = *(volatile uint32_t *)(address & ~3U);
            value             = word >> ((address & 3U) * 8U);
        } else
            value = *in;
        if (is_psram(out)) {
            uintptr_t          address = (uintptr_t)out;
            unsigned           shift   = (address & 3U) * 8U;
            volatile uint32_t *word    = (volatile uint32_t *)(address & ~3U);
            *word                      = (*word & ~(255U << shift)) | ((uint32_t)value << shift);
        } else
            *out = value;
    }
    return dst;
}

static OPERATE_RET read_input(void *arg, uint32_t offset, void *dst, uint32_t len)
{
    if (fail_read)
        return OPRT_COM_ERROR;
    return tdl_camera_frame_read(arg, offset, dst, len);
}
static OPERATE_RET write_output(void *arg, const void *src, uint32_t len)
{
    (void)arg;
    if (fail_write)
        return OPRT_BUFFER_NOT_ENOUGH;
    uint32_t offset = jpeg_lengths[output_index];
    if (len > sizeof(jpeg_result[0]) - offset)
        return OPRT_BUFFER_NOT_ENOUGH;
    memcpy(jpeg_result[output_index] + offset, src, len);
    jpeg_lengths[output_index] += len;
    return OPRT_OK;
}

static void replace_latest_during_copy(void)
{
    TDL_CAMERA_FRAME_HANDLE_T    result = NULL;
    const TDL_CAMERA_PHOTO_CFG_T cfg    = {.quality = 75};
    if (tdl_camera_take_photo(&test_device, &cfg, &result) != OPRT_EXCEED_UPPER_LIMIT || result != NULL) {
        lifecycle_error = 1;
    }
    __camera_publish_latest(&test_device, &next_node.tdd_frame);
    tdl_camera_release_tdd_frame(&test_device, &next_node.tdd_frame);
    if (first_node.refs != 1U)
        lifecycle_error = 2;
}

int test_main(void)
{
    TDL_CAMERA_FRAME_HANDLE_T frame = NULL, copy = NULL;
    uint8_t                   source[18 * 9 * 2];
    uint8_t                   out[sizeof(source)];
    CHECK(tdl_camera_frame_create(0, &frame) == OPRT_INVALID_PARM && frame == NULL);
    CHECK(tdl_camera_frame_create(sizeof(source), &frame) == OPRT_OK);
    CHECK(tdl_camera_frame_create(sizeof(source), &copy) == OPRT_OK);
    for (unsigned i = 0; i < sizeof(source); ++i)
        source[i] = (uint8_t)i;
    CHECK(tdl_camera_frame_append(frame, source, sizeof(source)) == OPRT_OK);
    CHECK(tdl_camera_frame_read(frame, 1, out, 17) == OPRT_OK);
    CHECK(memcmp(out, source + 1, 17) == 0);
    CHECK(tdl_camera_frame_read(frame, sizeof(source), NULL, 0) == OPRT_OK);
    CHECK(tdl_camera_frame_read(frame, sizeof(source), out, 1) == OPRT_INVALID_PARM);
    CHECK(tdl_camera_frame_append(frame, source, 1) == OPRT_BUFFER_NOT_ENOUGH);
    CHECK(tdl_camera_frame_copy(copy, frame) == OPRT_OK);
    CHECK(tdl_camera_frame_read(copy, 0, out, sizeof(out)) == OPRT_OK);
    CHECK(memcmp(out, source, sizeof(out)) == 0);
    copy->info.capacity = 1;
    CHECK(tdl_camera_frame_copy(copy, frame) == OPRT_BUFFER_NOT_ENOUGH && copy->info.data_len == 0);
    CHECK(tdl_camera_frame_release(copy) == OPRT_OK);
    struct tdl_camera_frame borrowed = {0};
    CHECK(tdl_camera_frame_release(&borrowed) == OPRT_INVALID_PARM);

    frame->info.width  = 18;
    frame->info.height = 9;
    frame->info.stride = 36;
    for (unsigned order = 0; order < 2; ++order) {
        frame->info.data_len = 0;
        for (unsigned i = 0; i < sizeof(source); i += 4) {
            source[i]     = order ? 100 : 80;
            source[i + 1] = order ? 80 : 100;
            source[i + 2] = order ? 100 : 180;
            source[i + 3] = order ? 180 : 100;
        }
        CHECK(tdl_camera_frame_append(frame, source, sizeof(source)) == OPRT_OK);
        TAL_IMAGE_JPEG_ENCODE_T cfg = {
            .width   = 18,
            .height  = 9,
            .stride  = 36,
            .order   = order,
            .quality = 90,
            .context = frame,
            .read    = read_input,
            .write   = write_output,
        };
        output_index = order;
        int baseline = live;
        CHECK(tal_image_jpeg_encode_yuv422(&cfg) == OPRT_OK);
        CHECK(live == baseline);
        fail_read = 1;
        CHECK(tal_image_jpeg_encode_yuv422(&cfg) == OPRT_COM_ERROR && live == baseline);
        fail_read  = 0;
        fail_write = 1;
        CHECK(tal_image_jpeg_encode_yuv422(&cfg) == OPRT_BUFFER_NOT_ENOUGH && live == baseline);
        fail_write = 0;
        for (int n = 0; n < 8; ++n) {
            fail_after = n;
            CHECK(tal_image_jpeg_encode_yuv422(&cfg) != OPRT_OK && live == baseline);
            fail_after = -1;
        }
        cfg.width = 17;
        CHECK(tal_image_jpeg_encode_yuv422(&cfg) == OPRT_INVALID_PARM);
    }
    INIT_LIST_HEAD(&test_device.raw_frame_node_list);
    INIT_LIST_HEAD(&test_device.encoded_frame_node_list);
    test_device.tdd_hdl = &test_device;
    test_device.is_open = true;
    test_device.is_streaming = true;
    tuya_list_add(&test_device.node, &sg_camera_list);
    CAMERA_FRAME_NODE_T *nodes[2] = {&first_node, &next_node};
    for (unsigned i = 0; i < 2; ++i) {
        nodes[i]->refs                     = 1;
        nodes[i]->buf_len                  = frame->info.capacity;
        nodes[i]->tdd_frame.sys_param      = nodes[i];
        nodes[i]->tdd_frame.frame.data     = frame->data;
        nodes[i]->tdd_frame.frame.width    = 18;
        nodes[i]->tdd_frame.frame.height   = 9;
        nodes[i]->tdd_frame.frame.data_len = sizeof(source);
        nodes[i]->tdd_frame.frame.fmt      = TUYA_FRAME_FMT_YUV422;
    }
    TDL_CAMERA_FRAME_HANDLE_T    photo     = NULL;
    const TDL_CAMERA_PHOTO_CFG_T photo_cfg = {.quality = 75};
    CHECK(tdl_camera_take_photo(&test_device, &photo_cfg, &photo) == OPRT_RESOURCE_NOT_READY);
    __camera_publish_latest(&test_device, &first_node.tdd_frame);
    tdl_camera_release_tdd_frame(&test_device, &first_node.tdd_frame);
    CHECK(first_node.refs == 1);
    int baseline = live;
    for (int n = 0; n < 5; ++n) {
        fail_after = n;
        CHECK(tdl_camera_take_photo(&test_device, &photo_cfg, &photo) != OPRT_OK);
        CHECK(photo == NULL && !test_device.photo_busy && first_node.refs == 1 && live == baseline);
        fail_after = -1;
    }

    during_copy = replace_latest_during_copy;
    CHECK(tdl_camera_take_photo(&test_device, &photo_cfg, &photo) == OPRT_OK);
    CHECK(lifecycle_error == 0 && first_node.refs == 0 && next_node.refs == 1);
    CHECK(test_device.latest == &next_node.tdd_frame && !test_device.photo_busy);
    CHECK(tdl_camera_dev_close(&test_device) == OPRT_OK && next_node.refs == 0);
    CHECK(tdl_camera_frame_read(photo, 0, out, 2) == OPRT_OK && out[0] == 255 && out[1] == 216);
    CHECK(tdl_camera_frame_release(photo) == OPRT_OK);
    CHECK(tdl_camera_take_photo(&test_device, &photo_cfg, &photo) == OPRT_RESOURCE_NOT_READY);
    sg_dvp_dev                    = (CAMERA_DVP_DEV_T *)&test_device;
    TDD_CAMERA_FRAME_T *abandoned = tdl_camera_create_tdd_frame(&test_device, TUYA_FRAME_FMT_YUV422);
    CHECK(abandoned != NULL);
    TUYA_DVP_FRAME_MANAGE_T returned = {0};
    returned.arg                     = abandoned;
    CHECK(__tdd_dvp_frame_post_handler(&returned, NULL) == OPRT_OK);
    CHECK(((CAMERA_FRAME_NODE_T *)abandoned->sys_param)->refs == 0);
    abandoned = tdl_camera_create_tdd_frame(&test_device, TUYA_FRAME_FMT_YUV422);
    CHECK(abandoned != NULL);
    returned.arg               = abandoned;
    returned.is_frame_complete = 1;
    returned.data_len          = sizeof(source);
    CHECK(__tdd_dvp_frame_post_handler(&returned, NULL) != OPRT_OK);
    CHECK(((CAMERA_FRAME_NODE_T *)abandoned->sys_param)->refs == 0);
    TDL_CAMERA_FRAME_HANDLE_T full = NULL;
    CHECK(tdl_camera_frame_create(320U * 240U * 2U, &full) == OPRT_OK);
    uint8_t row[640];
    for (unsigned x = 0; x < sizeof(row); x += 4) {
        row[x]     = 80;
        row[x + 1] = 100;
        row[x + 2] = 180;
        row[x + 3] = 100;
    }
    for (unsigned y = 0; y < 240; ++y) {
        CHECK(tdl_camera_frame_append(full, row, sizeof(row)) == OPRT_OK);
    }
    TAL_IMAGE_JPEG_ENCODE_T full_cfg = {
        .width   = 320,
        .height  = 240,
        .stride  = 640,
        .order   = TUYA_YUV422_UYVY,
        .quality = 75,
        .context = full,
        .read    = read_input,
        .write   = write_output,
    };
    output_index = 2;
    CHECK(tal_image_jpeg_encode_yuv422(&full_cfg) == OPRT_OK);
    /* Four distinct luma quadrants, with the camera's two possible byte orders. */
    test_device.is_open = test_device.is_streaming = true;
    test_device.latest = &first_node.tdd_frame;
    first_node.refs = 1;
    first_node.buf_len = full->info.capacity;
    first_node.tdd_frame.frame.data = full->data;
    first_node.tdd_frame.frame.width = 320;
    first_node.tdd_frame.frame.height = 240;
    first_node.tdd_frame.frame.data_len = 320 * 240 * 2;
    for (unsigned rotate = 0; rotate < 2; ++rotate) {
        full->info.data_len = 0;
        test_device.info.yuv_order = rotate ? TUYA_YUV422_YUYV : TUYA_YUV422_UYVY;
        for (unsigned y = 0; y < 240; ++y) {
            for (unsigned x = 0; x < 320; ++x) {
                row[2 * x + (1 - rotate)] = 40 + 50 * (x >= 160) + 100 * (y >= 120);
                row[2 * x + rotate] = (x & 1) ? 145 : 110;
            }
            CHECK(tdl_camera_frame_append(full, row, sizeof(row)) == OPRT_OK);
        }
        TDL_CAMERA_PHOTO_CFG_T oriented = {
            .quality = 90,
            .transform = rotate ? TDL_CAMERA_PHOTO_ROTATE_90_CW : TDL_CAMERA_PHOTO_MIRROR_X,
        };
        CHECK(tdl_camera_take_photo(&test_device, &oriented, &photo) == OPRT_OK);
        CHECK(photo->info.width == (rotate ? 240 : 320) && photo->info.height == (rotate ? 320 : 240));
        jpeg_lengths[3 + rotate] = photo->info.data_len;
        CHECK(photo->info.data_len <= sizeof(jpeg_result[0]));
        CHECK(tdl_camera_frame_read(photo, 0, jpeg_result[3 + rotate], photo->info.data_len) == OPRT_OK);
        CHECK(tdl_camera_frame_release(photo) == OPRT_OK);
    }
    CHECK(tdl_camera_dev_close(&test_device) == OPRT_OK);
    CHECK(tdl_camera_frame_release(full) == OPRT_OK);
    CHECK(tdl_camera_frame_release(frame) == OPRT_OK && live == 0);
    return 0;
}
