/**
 * @file tdd_camera_mipi_csi.c
 * @brief TDD MIPI-CSI camera driver bridging tkl_mipi_csi into the TDL camera pool.
 *
 * ch1 is pulled and routed to YUYV through a format table (a source that
 * already delivers YUV422 is copied straight through), ch3 is pushed through a
 * per-format stream policy (e.g. hardware JPEG). The driver keeps one physical
 * owner and a staged, retryable stop sequence.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"

#if defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)

#include "tkl_mipi_csi.h"
#include "tkl_system.h"
#include "tdd_camera_mipi_csi.h"

#define TAL_ENTER_CRITICAL() TKL_ENTER_CRITICAL()
#define TAL_EXIT_CRITICAL()  TKL_EXIT_CRITICAL()

#define MIPI_CSI_PULL_TASK_STACK     4096U
#define MIPI_CSI_PULL_TASK_PRIO      THREAD_PRIO_1
#define MIPI_CSI_RECOVER_TASK_STACK  3072U
#define MIPI_CSI_RECOVER_TASK_PRIO   THREAD_PRIO_1
#define MIPI_CSI_GET_TIMEOUT_MS      100U
#define MIPI_CSI_AUX_EXIT_TIMEOUT_MS 500U
#define MIPI_CSI_PUSH_QUIESCE_MS     500U
#define MIPI_CSI_RECOVER_PERIOD_MS   10U
#define MIPI_CSI_FREE_RING_CAP       64U
#define MIPI_CSI_RAW_PIXEL_BYTES     2U

typedef enum {
    MIPI_CSI_ST_CLOSED = 0,
    MIPI_CSI_ST_OPENING,
    MIPI_CSI_ST_RUNNING,
    MIPI_CSI_ST_STOPPING,
} MIPI_CSI_STATE_E;

typedef struct TDD_MIPI_CSI_DEV_S TDD_MIPI_CSI_DEV_T;

/**
 * @brief Encoded-stream policy, one instance per encoded format.
 *
 * The driver never branches on the encoded format itself: open() installs the
 * matching policy, and every format-specific step is reached through it.
 */
typedef struct {
    TDL_CAMERA_FMT_E tdl_fmt; /**< the TDL encoded-format bit this policy serves */
    TUYA_FRAME_FMT_E fmt;     /**< stream format handed to tkl_mipi_csi for ch3 */
    /**
     * @brief Program the ch3 output entry (gop/level) for this format.
     */
    void (*on_open)(TDD_MIPI_CSI_DEV_T *dev, TUYA_MEDIA_OUTPUT_CFG_T *output);
    /**
     * @brief Handle one pushed ch3 buffer; the caller owns the in-flight counter.
     */
    void (*on_frame)(TDD_MIPI_CSI_DEV_T *dev, const TUYA_MEDIA_BUF_T *buf);
    /**
     * @brief Release per-session stream state after a successful stop.
     */
    void (*on_close)(TDD_MIPI_CSI_DEV_T *dev);
} MIPI_CSI_ENC_POLICY_T;

/**
 * @brief ch1 source-format route: byte size plus the conversion to YUYV.
 *
 * A NULL convert means the source already is YUYV/YUV422, so the frame is
 * copied straight through without any per-pixel work.
 */
typedef struct {
    TUYA_FRAME_FMT_E in_fmt;
    uint32_t         bytes_num; /**< source bytes = width * height * num / den */
    uint32_t         bytes_den;
    void (*convert)(const uint8_t *src, uint8_t *dst, uint16_t width, uint16_t height);
} MIPI_CSI_RAW_ROUTE_T;

struct TDD_MIPI_CSI_DEV_S {
    TDD_CAMERA_MIPI_CSI_CFG_T cfg;
    MUTEX_HANDLE              dev_lock;
    MIPI_CSI_STATE_E          state;
    bool                      close_in_progress;

    bool pull_exited;
    bool hw_stopped;
    bool push_quiescent;
    bool deinitialized;

    volatile bool pull_stop;
    THREAD_HANDLE pull_thread;
    SEM_HANDLE    pull_exit_sem;

    volatile bool recover_stop;
    THREAD_HANDLE recover_thread;
    SEM_HANDLE    recover_exit_sem;

    bool                         raw_enabled;
    bool                         enc_enabled;
    const MIPI_CSI_ENC_POLICY_T *enc_policy;

    uint16_t frame_id;
    uint32_t enc_frame_id;

    volatile uint32_t in_flight_push_cbs;

    TUYA_MEDIA_BUF_T *free_ring[MIPI_CSI_FREE_RING_CAP];
    uint32_t          free_head;
    uint32_t          free_tail;
    uint32_t          free_count;
};

static MUTEX_HANDLE        sg_owner_lock   = NULL;
static TDD_MIPI_CSI_DEV_T *sg_active_owner = NULL;

static uint32_t __popcount32(uint32_t value)
{
    uint32_t count = 0;

    while (value != 0U) {
        count += value & 1U;
        value >>= 1U;
    }

    return count;
}

static OPERATE_RET __mipi_csi_owner_lock_init(void)
{
    if (sg_owner_lock != NULL) {
        return OPRT_OK;
    }
    return tal_mutex_create_init(&sg_owner_lock);
}

static const TUYA_MIPI_CSI_BOARD_CFG_T sg_board_cfg_default = {
    .port       = TUYA_I2C_NUM_0,
    .scl        = TUYA_GPIO_NUM_MAX,
    .sda        = TUYA_GPIO_NUM_MAX,
    .reset      = {TUYA_GPIO_NUM_MAX, TUYA_GPIO_LEVEL_HIGH},
    .power_ctrl = {TUYA_GPIO_NUM_MAX, TUYA_GPIO_LEVEL_HIGH},
    .clk        = TUYA_GPIO_NUM_MAX,
};

static bool __board_cfg_unset(const TUYA_MIPI_CSI_BOARD_CFG_T *board)
{
    return board->scl == 0 && board->sda == 0 && board->reset.pin == 0 && board->power_ctrl.pin == 0 && board->clk == 0;
}

static void __yuv420_to_yuyv(const uint8_t *src, uint8_t *dst, uint16_t width, uint16_t height)
{
    uint32_t       y_stride  = width;
    uint32_t       uv_stride = width / 2U;
    const uint8_t *y_plane   = src;
    const uint8_t *u_plane   = src + (uint32_t)width * height;
    const uint8_t *v_plane   = u_plane + ((uint32_t)width * height) / 4U;

    if ((((uintptr_t)src | (uintptr_t)dst) & 3U) == 0U && (width & 3U) == 0U && (height & 1U) == 0U) {
        uint32_t y_words = width >> 2;
        for (uint16_t row = 0; row < height; row += 2U) {
            const uint32_t *y_row0 = (const uint32_t *)(y_plane + (uint32_t)row * y_stride);
            const uint32_t *y_row1 = (const uint32_t *)(y_plane + (uint32_t)(row + 1U) * y_stride);
            const uint16_t *u_row  = (const uint16_t *)(u_plane + (uint32_t)(row >> 1) * uv_stride);
            const uint16_t *v_row  = (const uint16_t *)(v_plane + (uint32_t)(row >> 1) * uv_stride);
            uint32_t       *out0   = (uint32_t *)(dst + (uint32_t)row * width * 2U);
            uint32_t       *out1   = (uint32_t *)(dst + (uint32_t)(row + 1U) * width * 2U);

            for (uint32_t i = 0; i < y_words; i++) {
                uint32_t y0    = y_row0[i];
                uint32_t y1    = y_row1[i];
                uint32_t u2    = u_row[i];
                uint32_t v2    = v_row[i];
                uint32_t uv_lo = ((u2 & 0x00FFU) << 8) | ((v2 & 0x00FFU) << 24);
                uint32_t uv_hi = (u2 & 0xFF00U) | ((v2 & 0xFF00U) << 16);

                out0[0] = (y0 & 0x00FFU) | ((y0 & 0xFF00U) << 8) | uv_lo;
                out0[1] = ((y0 >> 16) & 0x00FFU) | ((y0 >> 8) & 0xFF0000U) | uv_hi;
                out1[0] = (y1 & 0x00FFU) | ((y1 & 0xFF00U) << 8) | uv_lo;
                out1[1] = ((y1 >> 16) & 0x00FFU) | ((y1 >> 8) & 0xFF0000U) | uv_hi;
                out0 += 2;
                out1 += 2;
            }
        }
        return;
    }

    for (uint16_t row = 0; row < height; row++) {
        const uint8_t *y_row = y_plane + (uint32_t)row * y_stride;
        const uint8_t *u_row = u_plane + (uint32_t)(row >> 1) * uv_stride;
        const uint8_t *v_row = v_plane + (uint32_t)(row >> 1) * uv_stride;
        uint8_t       *out   = dst + (uint32_t)row * width * 2U;

        for (uint16_t col = 0; col < width; col += 2U) {
            uint16_t uv_idx = col >> 1;
            out[0]          = y_row[col];
            out[1]          = u_row[uv_idx];
            out[2]          = y_row[col + 1U];
            out[3]          = v_row[uv_idx];
            out += 4U;
        }
    }
}

static void __nv12_to_yuyv(const uint8_t *src, uint8_t *dst, uint16_t width, uint16_t height)
{
    const uint8_t *y_plane  = src;
    const uint8_t *uv_plane = src + (uint32_t)width * height;

    for (uint16_t row = 0; row < height; row++) {
        const uint8_t *y_row  = y_plane + (uint32_t)row * width;
        const uint8_t *uv_row = uv_plane + (uint32_t)(row >> 1) * width;
        uint8_t       *out    = dst + (uint32_t)row * width * 2U;

        for (uint16_t col = 0; col < width; col += 2U) {
            out[0] = y_row[col];
            out[1] = uv_row[col];
            out[2] = y_row[col + 1U];
            out[3] = uv_row[col + 1U];
            out += 4U;
        }
    }
}

/**
 * @brief ch1 routing table. Ordering is irrelevant; lookups match in_fmt.
 *
 * A NULL convert entry means "already YUYV": the frame is copied as is, which
 * is the zero-conversion path a platform takes when its ISP outputs YUV422
 * directly instead of planar YUV420/NV12.
 */
static const MIPI_CSI_RAW_ROUTE_T sg_raw_routes[] = {
    {TUYA_FRAME_FMT_YUV420, 3U, 2U, __yuv420_to_yuyv},
    {TUYA_FRAME_FMT_NV12, 3U, 2U, __nv12_to_yuyv},
    {TUYA_FRAME_FMT_YUV422, 2U, 1U, NULL},
    {TUYA_FRAME_FMT_YUYV, 2U, 1U, NULL},
};

static const MIPI_CSI_RAW_ROUTE_T *__raw_route_lookup(TUYA_FRAME_FMT_E fmt)
{
    for (uint32_t i = 0U; i < (uint32_t)(sizeof(sg_raw_routes) / sizeof(sg_raw_routes[0])); i++) {
        if (sg_raw_routes[i].in_fmt == fmt) {
            return &sg_raw_routes[i];
        }
    }
    return NULL;
}

static void __tdd_mipi_csi_event_cb(TUYA_CAMERA_EVENT_E event, void *arg)
{
    (void)arg;
    switch (event) {
    case TUYA_CAMERA_EVENT_ERR_SENSOR:
    case TUYA_CAMERA_EVENT_ERR_CSI:
    case TUYA_CAMERA_EVENT_ERR_OVERFLOW_CH1:
    case TUYA_CAMERA_EVENT_ERR_TIMEOUT_CH1:
        PR_ERR("mipi csi event error: %d", event);
        break;
    default:
        PR_DEBUG("mipi csi event: %d", event);
        break;
    }
}

static void __mipi_csi_free_media_buf(TUYA_MEDIA_BUF_T *buf)
{
    if (buf != NULL && buf->free_cb != NULL) {
        buf->free_cb(buf);
    }
}

static void __mipi_csi_defer_free(TDD_MIPI_CSI_DEV_T *dev, TUYA_MEDIA_BUF_T *buf)
{
    bool queued = false;

    if (buf == NULL) {
        return;
    }

    {
        TAL_ENTER_CRITICAL();
        if (dev->free_count < MIPI_CSI_FREE_RING_CAP) {
            dev->free_ring[dev->free_tail] = buf;
            dev->free_tail                 = (dev->free_tail + 1U) % MIPI_CSI_FREE_RING_CAP;
            dev->free_count++;
            queued = true;
        }
        TAL_EXIT_CRITICAL();
    }

    if (!queued) {
        __mipi_csi_free_media_buf(buf);
    }
}

static void __mipi_csi_drain_free(TDD_MIPI_CSI_DEV_T *dev)
{
    while (1) {
        TUYA_MEDIA_BUF_T *buf = NULL;
        bool              got = false;

        {
            TAL_ENTER_CRITICAL();
            if (dev->free_count > 0) {
                buf             = dev->free_ring[dev->free_head];
                dev->free_head  = (dev->free_head + 1U) % MIPI_CSI_FREE_RING_CAP;
                dev->free_count = dev->free_count - 1U;
                got             = true;
            }
            TAL_EXIT_CRITICAL();
        }

        if (!got) {
            break;
        }
        __mipi_csi_free_media_buf(buf);
    }
}

/* ------------------------------------------------------------------ */
/* JPEG stream policy                                                   */
/* ------------------------------------------------------------------ */
static void __tdd_mipi_csi_jpeg_open(TDD_MIPI_CSI_DEV_T *dev, TUYA_MEDIA_OUTPUT_CFG_T *output)
{
    (void)dev;
    /* A still-image encoder has no group-of-pictures or bitrate level; both
     * stay 0 so a platform that rejects them on ch3 keeps working. */
    output->gop   = 0U;
    output->level = (TUYA_ENCODE_BITRATE_LEVEL_E)0;
}

static void __tdd_mipi_csi_jpeg_frame(TDD_MIPI_CSI_DEV_T *dev, const TUYA_MEDIA_BUF_T *buf)
{
    TDD_CAMERA_FRAME_T *tdd_frame = NULL;
    OPERATE_RET         rt;

    if (buf == NULL || buf->buffer == NULL || buf->length == 0U || buf->width == 0U || buf->height == 0U ||
        buf->format != TUYA_FRAME_FMT_JPEG) {
        __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
        return;
    }

    tdd_frame = tdl_camera_create_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, TUYA_FRAME_FMT_JPEG);
    if (tdd_frame == NULL || tdd_frame->frame.data == NULL || buf->length > tdd_frame->frame.data_len) {
        if (tdd_frame != NULL) {
            tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
        }
        __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
        return;
    }

    memcpy(tdd_frame->frame.data, buf->buffer, buf->length);

    tdd_frame->frame.fmt             = TUYA_FRAME_FMT_JPEG;
    tdd_frame->frame.width           = buf->width;
    tdd_frame->frame.height          = buf->height;
    tdd_frame->frame.data_len        = buf->length;
    tdd_frame->frame.total_frame_len = buf->length;
    tdd_frame->frame.is_i_frame      = 1;
    tdd_frame->frame.is_complete     = 1;
    tdd_frame->frame.id              = (uint16_t)__atomic_add_fetch(&dev->enc_frame_id, 1U, __ATOMIC_RELAXED);

    rt = tdl_camera_post_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
    if (rt != OPRT_OK) {
        tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
    }

    __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
}

/* ------------------------------------------------------------------ */
/* Policy registry                                                      */
/* ------------------------------------------------------------------ */
static const MIPI_CSI_ENC_POLICY_T sg_enc_policy_jpeg = {
    .tdl_fmt  = TDL_CAMERA_FMT_JPEG,
    .fmt      = TUYA_FRAME_FMT_JPEG,
    .on_open  = __tdd_mipi_csi_jpeg_open,
    .on_frame = __tdd_mipi_csi_jpeg_frame,
    .on_close = NULL,
};

static const MIPI_CSI_ENC_POLICY_T *sg_enc_policies[] = {
    &sg_enc_policy_jpeg,
};

/**
 * @brief Pick the stream policy for a TDL encoded format bit.
 * @return the policy, or NULL when the format has no handler.
 */
static const MIPI_CSI_ENC_POLICY_T *__enc_policy_lookup(TDL_CAMERA_FMT_E enc_bit)
{
    if (enc_bit == (TDL_CAMERA_FMT_E)0) {
        return NULL;
    }
    for (uint32_t i = 0U; i < (uint32_t)(sizeof(sg_enc_policies) / sizeof(sg_enc_policies[0])); i++) {
        if (sg_enc_policies[i]->tdl_fmt == enc_bit) {
            return sg_enc_policies[i];
        }
    }
    return NULL;
}

static void __tdd_mipi_csi_enc_push_cb(const TUYA_MEDIA_BUF_T *buf)
{
    TDD_MIPI_CSI_DEV_T          *dev = __atomic_load_n(&sg_active_owner, __ATOMIC_ACQUIRE);
    const MIPI_CSI_ENC_POLICY_T *policy;

    if (dev == NULL) {
        __mipi_csi_free_media_buf((TUYA_MEDIA_BUF_T *)buf);
        return;
    }

    __atomic_add_fetch(&dev->in_flight_push_cbs, 1U, __ATOMIC_ACQ_REL);
    policy = dev->enc_policy;
    if (__atomic_load_n(&dev->state, __ATOMIC_ACQUIRE) != MIPI_CSI_ST_RUNNING || policy == NULL ||
        policy->on_frame == NULL) {
        __mipi_csi_free_media_buf((TUYA_MEDIA_BUF_T *)buf);
        __atomic_sub_fetch(&dev->in_flight_push_cbs, 1U, __ATOMIC_ACQ_REL);
        return;
    }

    policy->on_frame(dev, buf);
    __atomic_sub_fetch(&dev->in_flight_push_cbs, 1U, __ATOMIC_ACQ_REL);
}

static void __tdd_mipi_csi_deliver_raw(TDD_MIPI_CSI_DEV_T *dev, TUYA_MEDIA_BUF_T *buf)
{
    TDD_CAMERA_FRAME_T         *tdd_frame = NULL;
    const MIPI_CSI_RAW_ROUTE_T *route;
    uint64_t                    src_bytes;
    uint64_t                    dst_bytes;
    uint16_t                    width;
    uint16_t                    height;

    if (buf == NULL || buf->buffer == NULL || buf->width == 0U || buf->height == 0U) {
        return;
    }

    width  = buf->width;
    height = buf->height;
    if ((width & 1U) != 0U || (height & 1U) != 0U) {
        return;
    }

    route = __raw_route_lookup(buf->format);
    if (route == NULL) {
        return;
    }

    src_bytes = (uint64_t)width * height * route->bytes_num / route->bytes_den;
    dst_bytes = (uint64_t)width * height * MIPI_CSI_RAW_PIXEL_BYTES;

    tdd_frame = tdl_camera_create_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, TUYA_FRAME_FMT_YUV422);
    if (tdd_frame == NULL || tdd_frame->frame.data == NULL) {
        if (tdd_frame != NULL) {
            tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
        }
        return;
    }

    if ((uint64_t)buf->length < src_bytes || (uint64_t)tdd_frame->frame.data_len < dst_bytes) {
        tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
        return;
    }

    if (route->convert != NULL) {
        route->convert(buf->buffer, tdd_frame->frame.data, width, height);
    } else {
        memcpy(tdd_frame->frame.data, buf->buffer, (uint32_t)dst_bytes);
    }

    tdd_frame->frame.fmt             = TUYA_FRAME_FMT_YUV422;
    tdd_frame->frame.width           = width;
    tdd_frame->frame.height          = height;
    tdd_frame->frame.data_len        = (uint32_t)dst_bytes;
    tdd_frame->frame.total_frame_len = (uint32_t)dst_bytes;
    tdd_frame->frame.is_complete     = 1;
    tdd_frame->frame.id              = ++dev->frame_id;

    if (tdl_camera_post_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame) != OPRT_OK) {
        tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
    }
}

static void __tdd_mipi_csi_pull_task(void *arg)
{
    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)arg;

    while (!dev->pull_stop) {
        TUYA_MEDIA_BUF_T *media_buf = NULL;
        OPERATE_RET       rt;

        rt = tkl_mipi_csi_get_frame(TUYA_CAMERA_FRAME_CHANNEL_1, &media_buf, MIPI_CSI_GET_TIMEOUT_MS);
        if (rt != OPRT_OK || media_buf == NULL) {
            continue;
        }

        __tdd_mipi_csi_deliver_raw(dev, media_buf);
        __mipi_csi_free_media_buf(media_buf);
    }

    tal_semaphore_post(dev->pull_exit_sem);
}

static void __tdd_mipi_csi_recover_task(void *arg)
{
    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)arg;

    while (!dev->recover_stop) {
        __mipi_csi_drain_free(dev);
        tal_system_sleep(MIPI_CSI_RECOVER_PERIOD_MS);
    }

    __mipi_csi_drain_free(dev);
    tal_semaphore_post(dev->recover_exit_sem);
}

static OPERATE_RET __mipi_csi_stop_aux_threads(TDD_MIPI_CSI_DEV_T *dev)
{
    dev->pull_stop    = true;
    dev->recover_stop = true;

    if (dev->pull_thread != NULL) {
        if (dev->pull_exit_sem == NULL ||
            tal_semaphore_wait(dev->pull_exit_sem, MIPI_CSI_AUX_EXIT_TIMEOUT_MS) != OPRT_OK) {
            return OPRT_TIMEOUT;
        }
        (void)tal_thread_delete(dev->pull_thread);
        dev->pull_thread = NULL;
    }

    if (dev->recover_thread != NULL) {
        if (dev->recover_exit_sem == NULL ||
            tal_semaphore_wait(dev->recover_exit_sem, MIPI_CSI_AUX_EXIT_TIMEOUT_MS) != OPRT_OK) {
            return OPRT_TIMEOUT;
        }
        (void)tal_thread_delete(dev->recover_thread);
        dev->recover_thread = NULL;
    }

    return OPRT_OK;
}

static OPERATE_RET __mipi_csi_wait_push_quiescent(TDD_MIPI_CSI_DEV_T *dev)
{
    uint32_t waited = 0;

    while (__atomic_load_n(&dev->in_flight_push_cbs, __ATOMIC_ACQUIRE) != 0U) {
        if (waited >= MIPI_CSI_PUSH_QUIESCE_MS) {
            return OPRT_TIMEOUT;
        }
        tal_system_sleep(10);
        waited += 10U;
    }

    return OPRT_OK;
}

static OPERATE_RET __mipi_csi_stop_stages(TDD_MIPI_CSI_DEV_T *dev)
{
    OPERATE_RET rt;

    if (!dev->pull_exited) {
        rt = __mipi_csi_stop_aux_threads(dev);
        if (rt != OPRT_OK) {
            return rt;
        }
        dev->pull_exited = true;
    }

    if (!dev->hw_stopped) {
        rt = tkl_mipi_csi_stop();
        if (rt != OPRT_OK) {
            return rt;
        }
        dev->hw_stopped = true;
    }

    if (!dev->push_quiescent) {
        rt = __mipi_csi_wait_push_quiescent(dev);
        if (rt != OPRT_OK) {
            return rt;
        }
        dev->push_quiescent = true;
        __mipi_csi_drain_free(dev);
    }

    if (!dev->deinitialized) {
        rt = tkl_mipi_csi_deinit();
        if (rt != OPRT_OK) {
            return rt;
        }
        dev->deinitialized = true;
    }

    return OPRT_OK;
}

static void __mipi_csi_release_session_sems(TDD_MIPI_CSI_DEV_T *dev)
{
    __mipi_csi_drain_free(dev);

    if (dev->pull_exit_sem != NULL) {
        tal_semaphore_release(dev->pull_exit_sem);
        dev->pull_exit_sem = NULL;
    }
    if (dev->recover_exit_sem != NULL) {
        tal_semaphore_release(dev->recover_exit_sem);
        dev->recover_exit_sem = NULL;
    }
}

static OPERATE_RET __mipi_csi_validate_open_cfg(TDD_MIPI_CSI_DEV_T *dev, TDD_CAMERA_OPEN_CFG_T *cfg)
{
    uint32_t raw_bits;
    uint32_t enc_bits;
    uint32_t unknown_bits;

    if (cfg == NULL) {
        return OPRT_INVALID_PARM;
    }

    raw_bits     = (uint32_t)cfg->out_fmt & TDL_IMG_FMT_RAW_MASK;
    enc_bits     = (uint32_t)cfg->out_fmt & TDL_IMG_FMT_ENCODED_MASK;
    unknown_bits = (uint32_t)cfg->out_fmt & ~(uint32_t)(TDL_IMG_FMT_RAW_MASK | TDL_IMG_FMT_ENCODED_MASK);

    if (unknown_bits != 0U || (raw_bits | enc_bits) == 0U) {
        return OPRT_INVALID_PARM;
    }
    if (__popcount32(raw_bits) > 1U || __popcount32(enc_bits) > 1U) {
        return OPRT_NOT_SUPPORTED;
    }

    if (raw_bits != 0U) {
        if (raw_bits != (uint32_t)TDL_CAMERA_FMT_YUV422 ||
            (raw_bits & (uint32_t)dev->cfg.supported_fmts) == 0U) {
            return OPRT_NOT_SUPPORTED;
        }
    }

    if (enc_bits != 0U) {
        if ((enc_bits & (uint32_t)dev->cfg.supported_fmts) == 0U) {
            return OPRT_NOT_SUPPORTED;
        }
        if (__enc_policy_lookup((TDL_CAMERA_FMT_E)enc_bits) == NULL) {
            return OPRT_NOT_SUPPORTED;
        }
    }

    if (cfg->fps == 0U || cfg->fps > 255U) {
        return OPRT_INVALID_PARM;
    }
    if (cfg->width == 0U || cfg->height == 0U) {
        return OPRT_INVALID_PARM;
    }
    if ((cfg->width & 1U) != 0U || (cfg->height & 1U) != 0U) {
        return OPRT_NOT_SUPPORTED;
    }
    if (cfg->width > dev->cfg.max_width || cfg->height > dev->cfg.max_height || cfg->fps > dev->cfg.max_fps) {
        return OPRT_NOT_SUPPORTED;
    }

    return OPRT_OK;
}

static OPERATE_RET __mipi_csi_start(TDD_MIPI_CSI_DEV_T *dev, TDD_CAMERA_OPEN_CFG_T *cfg)
{
    TUYA_MEDIA_OUTPUT_CFG_T  outputs[2];
    TUYA_MIPI_CSI_BASE_CFG_T csi_cfg;
    uint8_t                  output_num = 0;
    OPERATE_RET              rt;

    dev->pull_exited    = false;
    dev->hw_stopped     = true;
    dev->push_quiescent = false;
    dev->deinitialized  = true;

    if (dev->pull_exit_sem == NULL) {
        rt = tal_semaphore_create_init(&dev->pull_exit_sem, 0, 1);
        if (rt != OPRT_OK) {
            return rt;
        }
    }
    if (dev->enc_enabled && dev->recover_exit_sem == NULL) {
        rt = tal_semaphore_create_init(&dev->recover_exit_sem, 0, 1);
        if (rt != OPRT_OK) {
            return rt;
        }
    }

    memset(outputs, 0, sizeof(outputs));
    if (dev->raw_enabled) {
        outputs[output_num].channel = TUYA_CAMERA_FRAME_CHANNEL_1;
        outputs[output_num].width   = cfg->width;
        outputs[output_num].height  = cfg->height;
        outputs[output_num].format  = dev->cfg.pull_fmt;
        outputs[output_num].cb      = NULL;
        outputs[output_num].arg     = NULL;
        output_num++;
    }
    if (dev->enc_enabled && dev->enc_policy != NULL) {
        outputs[output_num].channel = TUYA_CAMERA_FRAME_CHANNEL_3;
        outputs[output_num].width   = cfg->width;
        outputs[output_num].height  = cfg->height;
        outputs[output_num].format  = dev->enc_policy->fmt;
        outputs[output_num].cb      = __tdd_mipi_csi_enc_push_cb;
        outputs[output_num].arg     = dev;
        if (dev->enc_policy->on_open != NULL) {
            dev->enc_policy->on_open(dev, &outputs[output_num]);
        }
        output_num++;
    }

    memset(&csi_cfg, 0, sizeof(csi_cfg));
    csi_cfg.board_cfg         = dev->cfg.board_cfg;
    csi_cfg.sensor_cfg.width  = dev->cfg.sensor_cfg.width ? dev->cfg.sensor_cfg.width : cfg->width;
    csi_cfg.sensor_cfg.height = dev->cfg.sensor_cfg.height ? dev->cfg.sensor_cfg.height : cfg->height;
    csi_cfg.sensor_cfg.fps    = (uint8_t)cfg->fps;
    csi_cfg.sensor_cfg.format = dev->cfg.sensor_cfg.format ? dev->cfg.sensor_cfg.format : dev->cfg.pull_fmt;
    csi_cfg.output_num        = output_num;
    csi_cfg.outputs           = outputs;
    csi_cfg.event_cb          = __tdd_mipi_csi_event_cb;
    csi_cfg.event_arg         = dev;

    rt = tkl_mipi_csi_init(&csi_cfg);
    if (rt != OPRT_OK) {
        return rt;
    }
    dev->deinitialized = false;

    if (dev->cfg.mirror || dev->cfg.flip) {
        (void)tkl_mipi_csi_set_mirror_flip((BOOL_T)dev->cfg.mirror, (BOOL_T)dev->cfg.flip);
    }

    rt = tkl_mipi_csi_start();
    if (rt != OPRT_OK) {
        return rt;
    }
    dev->hw_stopped = false;

    if (dev->enc_enabled) {
        THREAD_CFG_T recover_cfg = {
            .thrdname   = "mipi_csi_idr",
            .stackDepth = MIPI_CSI_RECOVER_TASK_STACK,
            .priority   = MIPI_CSI_RECOVER_TASK_PRIO,
        };

        rt = tal_thread_create_and_start(&dev->recover_thread, NULL, NULL, __tdd_mipi_csi_recover_task, dev,
                                         &recover_cfg);
        if (rt != OPRT_OK) {
            return rt;
        }
    }

    if (dev->raw_enabled) {
        THREAD_CFG_T pull_cfg = {
            .thrdname   = "mipi_csi_pull",
            .stackDepth = MIPI_CSI_PULL_TASK_STACK,
            .priority   = MIPI_CSI_PULL_TASK_PRIO,
        };

        dev->pull_stop = false;
        rt = tal_thread_create_and_start(&dev->pull_thread, NULL, NULL, __tdd_mipi_csi_pull_task, dev, &pull_cfg);
        if (rt != OPRT_OK) {
            return rt;
        }
    }

    return OPRT_OK;
}

static OPERATE_RET __mipi_csi_finish_stop(TDD_MIPI_CSI_DEV_T *dev)
{
    OPERATE_RET rt = __mipi_csi_stop_stages(dev);

    if (rt == OPRT_OK) {
        if (dev->enc_policy != NULL && dev->enc_policy->on_close != NULL) {
            dev->enc_policy->on_close(dev);
        }
        __mipi_csi_release_session_sems(dev);
    }

    tal_mutex_lock(sg_owner_lock);
    tal_mutex_lock(dev->dev_lock);
    if (rt == OPRT_OK) {
        dev->state = MIPI_CSI_ST_CLOSED;
        if (sg_active_owner == dev) {
            sg_active_owner = NULL;
        }
        dev->pull_exited    = false;
        dev->hw_stopped     = false;
        dev->push_quiescent = false;
        dev->deinitialized  = false;
    } else {
        dev->state = MIPI_CSI_ST_STOPPING;
    }
    dev->close_in_progress = false;
    tal_mutex_unlock(dev->dev_lock);
    tal_mutex_unlock(sg_owner_lock);

    return rt;
}

static OPERATE_RET __tdd_mipi_csi_open(TDD_CAMERA_DEV_HANDLE_T device, TDD_CAMERA_OPEN_CFG_T *cfg)
{
    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)device;
    uint32_t            raw_bits;
    uint32_t            enc_bits;
    OPERATE_RET         rt;

    if (dev == NULL || cfg == NULL) {
        return OPRT_INVALID_PARM;
    }

    rt = __mipi_csi_owner_lock_init();
    if (rt != OPRT_OK) {
        return rt;
    }

    rt = __mipi_csi_validate_open_cfg(dev, cfg);
    if (rt != OPRT_OK) {
        return rt;
    }

    tal_mutex_lock(sg_owner_lock);
    tal_mutex_lock(dev->dev_lock);
    if (dev->state == MIPI_CSI_ST_STOPPING && !dev->close_in_progress &&
        (sg_active_owner == NULL || sg_active_owner == dev)) {
        dev->close_in_progress = true;
        tal_mutex_unlock(dev->dev_lock);
        tal_mutex_unlock(sg_owner_lock);
        rt = __mipi_csi_finish_stop(dev);
        if (rt != OPRT_OK) {
            return rt;
        }
        tal_mutex_lock(sg_owner_lock);
        tal_mutex_lock(dev->dev_lock);
    }
    if (dev->state != MIPI_CSI_ST_CLOSED || (sg_active_owner != NULL && sg_active_owner != dev)) {
        tal_mutex_unlock(dev->dev_lock);
        tal_mutex_unlock(sg_owner_lock);
        return OPRT_RESOURCE_NOT_READY;
    }
    sg_active_owner        = dev;
    dev->state             = MIPI_CSI_ST_OPENING;
    dev->close_in_progress = false;
    tal_mutex_unlock(dev->dev_lock);
    tal_mutex_unlock(sg_owner_lock);

    raw_bits = (uint32_t)cfg->out_fmt & TDL_IMG_FMT_RAW_MASK;
    enc_bits = (uint32_t)cfg->out_fmt & TDL_IMG_FMT_ENCODED_MASK;

    dev->raw_enabled        = (raw_bits != 0U);
    dev->enc_enabled        = (enc_bits != 0U);
    dev->enc_policy         = __enc_policy_lookup((TDL_CAMERA_FMT_E)enc_bits);
    dev->frame_id           = 0;
    dev->enc_frame_id       = 0;
    dev->pull_stop          = false;
    dev->recover_stop       = false;
    dev->in_flight_push_cbs = 0;

    rt = __mipi_csi_start(dev, cfg);
    if (rt != OPRT_OK) {
        tal_mutex_lock(dev->dev_lock);
        dev->close_in_progress = true;
        dev->state             = MIPI_CSI_ST_STOPPING;
        tal_mutex_unlock(dev->dev_lock);
        (void)__mipi_csi_finish_stop(dev);
        return rt;
    }

    tal_mutex_lock(sg_owner_lock);
    tal_mutex_lock(dev->dev_lock);
    dev->state = MIPI_CSI_ST_RUNNING;
    tal_mutex_unlock(dev->dev_lock);
    tal_mutex_unlock(sg_owner_lock);

    PR_NOTICE("tdd_camera_mipi_csi open ok: %ux%u@%ufps fmt=0x%x", cfg->width, cfg->height, cfg->fps,
              (unsigned)cfg->out_fmt);
    return OPRT_OK;
}

static OPERATE_RET __tdd_mipi_csi_close(TDD_CAMERA_DEV_HANDLE_T device)
{
    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)device;
    OPERATE_RET         rt;
    bool                proceed    = false;
    bool                was_closed = false;

    if (dev == NULL) {
        return OPRT_INVALID_PARM;
    }

    rt = __mipi_csi_owner_lock_init();
    if (rt != OPRT_OK) {
        return rt;
    }

    tal_mutex_lock(sg_owner_lock);
    tal_mutex_lock(dev->dev_lock);
    if (dev->state == MIPI_CSI_ST_CLOSED) {
        was_closed = true;
    } else if (dev->state != MIPI_CSI_ST_OPENING && !dev->close_in_progress) {
        dev->close_in_progress = true;
        dev->state             = MIPI_CSI_ST_STOPPING;
        proceed                = true;
    }
    tal_mutex_unlock(dev->dev_lock);
    tal_mutex_unlock(sg_owner_lock);

    if (was_closed) {
        return OPRT_OK;
    }
    if (!proceed) {
        return OPRT_RESOURCE_NOT_READY;
    }

    return __mipi_csi_finish_stop(dev);
}

static OPERATE_RET __tdd_mipi_csi_set_bitrate(TDD_CAMERA_DEV_HANDLE_T device, uint32_t kbps)
{
    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)device;
    OPERATE_RET         rt  = OPRT_RESOURCE_NOT_READY;

    if (dev == NULL || kbps == 0U) {
        return OPRT_INVALID_PARM;
    }
    if (kbps > UINT32_MAX / 1000U) {
        return OPRT_INVALID_PARM;
    }

    tal_mutex_lock(dev->dev_lock);
    if (dev->state == MIPI_CSI_ST_RUNNING && dev->enc_enabled) {
        rt = tkl_mipi_csi_set_bitrate(kbps * 1000U);
    }
    tal_mutex_unlock(dev->dev_lock);

    return rt;
}

OPERATE_RET tdd_camera_mipi_csi_register(char *name, const TDD_CAMERA_MIPI_CSI_CFG_T *cfg)
{
    TDD_MIPI_CSI_DEV_T       *dev = NULL;
    TDD_CAMERA_INTFS_T        intfs;
    TDD_CAMERA_DEV_INFO_T     dev_info;
    TUYA_MIPI_CSI_BOARD_CFG_T board_default = sg_board_cfg_default;
    OPERATE_RET               rt;

    if (name == NULL || cfg == NULL) {
        return OPRT_INVALID_PARM;
    }

    rt = __mipi_csi_owner_lock_init();
    if (rt != OPRT_OK) {
        return rt;
    }

    dev = (TDD_MIPI_CSI_DEV_T *)tal_malloc(sizeof(TDD_MIPI_CSI_DEV_T));
    if (dev == NULL) {
        return OPRT_MALLOC_FAILED;
    }

    memset(dev, 0, sizeof(*dev));
    dev->cfg = *cfg;

    if (dev->cfg.supported_fmts == 0) {
        dev->cfg.supported_fmts = TDL_CAMERA_FMT_YUV422;
    }
    if (dev->cfg.max_width == 0) {
        dev->cfg.max_width = dev->cfg.sensor_cfg.width;
    }
    if (dev->cfg.max_height == 0) {
        dev->cfg.max_height = dev->cfg.sensor_cfg.height;
    }
    if (dev->cfg.max_fps == 0) {
        dev->cfg.max_fps = dev->cfg.sensor_cfg.fps;
    }
    if (dev->cfg.pull_fmt == 0) {
        dev->cfg.pull_fmt = TUYA_FRAME_FMT_YUV420;
    }
    if (__board_cfg_unset(&dev->cfg.board_cfg)) {
        dev->cfg.board_cfg = board_default;
    }

    if (__raw_route_lookup(dev->cfg.pull_fmt) == NULL) {
        tal_free(dev);
        return OPRT_NOT_SUPPORTED;
    }

    dev->state = MIPI_CSI_ST_CLOSED;
    rt         = tal_mutex_create_init(&dev->dev_lock);
    if (rt != OPRT_OK) {
        tal_free(dev);
        return rt;
    }

    memset(&intfs, 0, sizeof(intfs));
    intfs.open        = __tdd_mipi_csi_open;
    intfs.close       = __tdd_mipi_csi_close;
    intfs.set_bitrate = __tdd_mipi_csi_set_bitrate;

    memset(&dev_info, 0, sizeof(dev_info));
    dev_info.type           = TDL_CAMERA_MIPI_CSI;
    dev_info.max_fps        = dev->cfg.max_fps;
    dev_info.max_width      = dev->cfg.max_width;
    dev_info.max_height     = dev->cfg.max_height;
    dev_info.supported_fmts = dev->cfg.supported_fmts;
    dev_info.yuv_order      = TUYA_YUV422_YUYV;

    rt = tdl_camera_device_register(name, (TDD_CAMERA_DEV_HANDLE_T)dev, &intfs, &dev_info);
    if (rt != OPRT_OK) {
        tal_mutex_release(dev->dev_lock);
        tal_free(dev);
        return rt;
    }

    return OPRT_OK;
}

#endif /* ENABLE_MIPI_CSI */
