/**
 * @file tdd_camera_mipi_csi.c
 * @brief TDD MIPI-CSI camera driver bridging tkl_mipi_csi into the TDL camera pool.
 *
 * ch1 is pulled and converted to YUYV, ch3 is pushed as H.264 (with a
 * random-access recovery gate) or hardware JPEG. The driver keeps one physical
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
#define MIPI_CSI_AUX_EXIT_TIMEOUT_MS 100U
#define MIPI_CSI_PUSH_QUIESCE_MS     500U
#define MIPI_CSI_IDR_RETRY_MS        100U
#define MIPI_CSI_RECOVER_PERIOD_MS   10U
#define MIPI_CSI_FREE_RING_CAP       64U
#define MIPI_CSI_RAW_PIXEL_BYTES     2U
#define MIPI_CSI_SPS_PPS_CACHE_MAX   256U

typedef enum {
    MIPI_CSI_ST_CLOSED = 0,
    MIPI_CSI_ST_OPENING,
    MIPI_CSI_ST_RUNNING,
    MIPI_CSI_ST_STOPPING,
} MIPI_CSI_STATE_E;

typedef struct {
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

    bool raw_enabled;
    bool enc_enabled;
    TUYA_FRAME_FMT_E enc_fmt;

    uint16_t frame_id;
    uint32_t enc_frame_id;

    volatile uint32_t in_flight_push_cbs;
    volatile bool     wait_random_access;
    volatile bool     need_idr;
    volatile uint32_t push_drop_seq;
    uint32_t          last_idr_ms;

    TUYA_MEDIA_BUF_T *free_ring[MIPI_CSI_FREE_RING_CAP];
    uint32_t          free_head;
    uint32_t          free_tail;
    uint32_t          free_count;

    uint8_t  sps_pps_cache[MIPI_CSI_SPS_PPS_CACHE_MAX];
    uint32_t sps_pps_len;
} TDD_MIPI_CSI_DEV_T;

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

static void __mipi_csi_mark_drop(TDD_MIPI_CSI_DEV_T *dev)
{
    uint32_t irq_mask = tkl_system_enter_critical();
    dev->push_drop_seq++;
    dev->wait_random_access = true;
    dev->need_idr           = true;
    tkl_system_exit_critical(irq_mask);
}

typedef struct {
    const uint8_t *nal;
    uint32_t       len;
    uint32_t       byte_pos;
    uint8_t        cur_byte;
    uint8_t        bit_pos;
    uint8_t        zeros;
} H264_RBSP_READER_T;

static bool __rbsp_next_byte(H264_RBSP_READER_T *r, uint8_t *out)
{
    while (r->byte_pos < r->len) {
        uint8_t b = r->nal[r->byte_pos++];
        if (r->zeros >= 2U && b == 0x03U) {
            r->zeros = 0U;
            continue;
        }
        r->zeros = (b == 0U) ? (uint8_t)(r->zeros + 1U) : 0U;
        *out     = b;
        return true;
    }
    return false;
}

static bool __rbsp_read_bit(H264_RBSP_READER_T *r, uint32_t *bit)
{
    if (r->bit_pos == 0U) {
        if (!__rbsp_next_byte(r, &r->cur_byte)) {
            return false;
        }
        r->bit_pos = 8U;
    }
    r->bit_pos--;
    *bit = (uint32_t)((r->cur_byte >> r->bit_pos) & 1U);
    return true;
}

static bool __rbsp_read_bits(H264_RBSP_READER_T *r, uint8_t n, uint32_t *val)
{
    uint32_t v = 0U;
    for (uint8_t i = 0U; i < n; i++) {
        uint32_t b = 0U;
        if (!__rbsp_read_bit(r, &b)) {
            return false;
        }
        v = (v << 1) | b;
    }
    *val = v;
    return true;
}

static bool __rbsp_read_ue(H264_RBSP_READER_T *r, uint32_t *val)
{
    uint8_t  zeros = 0U;
    uint32_t b     = 0U;

    while (zeros < 16U) {
        if (!__rbsp_read_bit(r, &b)) {
            return false;
        }
        if (b != 0U) {
            break;
        }
        zeros++;
    }
    if (zeros >= 16U) {
        return false;
    }
    if (zeros == 0U) {
        *val = 0U;
        return true;
    }
    {
        uint32_t suffix = 0U;
        if (!__rbsp_read_bits(r, zeros, &suffix)) {
            return false;
        }
        *val = ((1U << zeros) - 1U) + suffix;
    }
    return true;
}

static bool __rbsp_read_se(H264_RBSP_READER_T *r, int32_t *val)
{
    uint32_t u = 0U;

    if (!__rbsp_read_ue(r, &u)) {
        return false;
    }
    *val = ((u & 1U) != 0U) ? (int32_t)((u + 1U) >> 1) : -(int32_t)(u >> 1);
    return true;
}

static bool __rbsp_check_trailing_bits(H264_RBSP_READER_T *r)
{
    uint32_t b = 0U;

    if (!__rbsp_read_bit(r, &b) || b != 1U) {
        return false;
    }
    while (r->bit_pos > 0U) {
        if (!__rbsp_read_bit(r, &b) || b != 0U) {
            return false;
        }
    }
    {
        uint8_t extra = 0U;
        if (__rbsp_next_byte(r, &extra)) {
            return false;
        }
    }
    return true;
}

static bool __rbsp_skip_hrd(H264_RBSP_READER_T *r)
{
    uint32_t cpb_cnt = 0U;
    uint32_t tmp     = 0U;

    if (!__rbsp_read_ue(r, &cpb_cnt) || cpb_cnt > 31U) {
        return false;
    }
    if (!__rbsp_read_bits(r, 8U, &tmp)) {
        return false;
    }
    for (uint32_t i = 0U; i <= cpb_cnt; i++) {
        if (!__rbsp_read_ue(r, &tmp) || !__rbsp_read_ue(r, &tmp) || !__rbsp_read_bits(r, 1U, &tmp)) {
            return false;
        }
    }
    return __rbsp_read_bits(r, 20U, &tmp);
}

static bool __rbsp_parse_vui(H264_RBSP_READER_T *r)
{
    uint32_t flag    = 0U;
    uint32_t tmp     = 0U;
    uint32_t nal_hrd = 0U;
    uint32_t vcl_hrd = 0U;

    if (!__rbsp_read_bits(r, 1U, &flag)) {
        return false;
    }
    if (flag != 0U) {
        uint32_t idc = 0U;
        if (!__rbsp_read_bits(r, 8U, &idc)) {
            return false;
        }
        if (idc == 255U && (!__rbsp_read_bits(r, 16U, &tmp) || !__rbsp_read_bits(r, 16U, &tmp))) {
            return false;
        }
    }
    if (!__rbsp_read_bits(r, 1U, &flag)) {
        return false;
    }
    if (flag != 0U && !__rbsp_read_bits(r, 1U, &tmp)) {
        return false;
    }
    if (!__rbsp_read_bits(r, 1U, &flag)) {
        return false;
    }
    if (flag != 0U) {
        uint32_t colour = 0U;
        if (!__rbsp_read_bits(r, 4U, &tmp) || !__rbsp_read_bits(r, 1U, &colour)) {
            return false;
        }
        if (colour != 0U && !__rbsp_read_bits(r, 24U, &tmp)) {
            return false;
        }
    }
    if (!__rbsp_read_bits(r, 1U, &flag)) {
        return false;
    }
    if (flag != 0U) {
        uint32_t top = 0U;
        uint32_t bot = 0U;
        if (!__rbsp_read_ue(r, &top) || top > 5U || !__rbsp_read_ue(r, &bot) || bot > 5U) {
            return false;
        }
    }
    if (!__rbsp_read_bits(r, 1U, &flag)) {
        return false;
    }
    if (flag != 0U) {
        if (!__rbsp_read_bits(r, 16U, &tmp) || !__rbsp_read_bits(r, 16U, &tmp) || !__rbsp_read_bits(r, 16U, &tmp) ||
            !__rbsp_read_bits(r, 16U, &tmp) || !__rbsp_read_bits(r, 1U, &tmp)) {
            return false;
        }
    }
    if (!__rbsp_read_bits(r, 1U, &nal_hrd)) {
        return false;
    }
    if (nal_hrd != 0U && !__rbsp_skip_hrd(r)) {
        return false;
    }
    if (!__rbsp_read_bits(r, 1U, &vcl_hrd)) {
        return false;
    }
    if (vcl_hrd != 0U && !__rbsp_skip_hrd(r)) {
        return false;
    }
    if ((nal_hrd != 0U || vcl_hrd != 0U) && !__rbsp_read_bits(r, 1U, &tmp)) {
        return false;
    }
    if (!__rbsp_read_bits(r, 1U, &tmp) || !__rbsp_read_bits(r, 1U, &flag)) {
        return false;
    }
    if (flag != 0U) {
        if (!__rbsp_read_bits(r, 1U, &tmp)) {
            return false;
        }
        for (uint8_t k = 0U; k < 6U; k++) {
            if (!__rbsp_read_ue(r, &tmp) || tmp > 16U) {
                return false;
            }
        }
    }
    return true;
}

static bool __rbsp_parse_sps(const uint8_t *nal, uint32_t len, uint32_t *sps_id_out, uint8_t *log2_fn_out)
{
    H264_RBSP_READER_T r           = {nal, len, 1U, 0U, 0U, 0U};
    uint32_t           profile_idc = 0U;
    uint32_t           constraint  = 0U;
    uint32_t           level_idc   = 0U;
    uint32_t           sps_id      = 0U;
    uint32_t           log2_fn     = 0U;
    uint32_t           poc_type    = 0U;
    uint32_t           max_ref     = 0U;
    uint32_t           gaps        = 0U;
    uint32_t           pic_w       = 0U;
    uint32_t           pic_h       = 0U;
    uint32_t           mbs_only    = 0U;
    uint32_t           direct_8x8  = 0U;
    uint32_t           crop        = 0U;
    uint32_t           vui         = 0U;
    uint32_t           tmp         = 0U;

    if (len < 6U) {
        return false;
    }
    if (!__rbsp_read_bits(&r, 8U, &profile_idc) || !__rbsp_read_bits(&r, 8U, &constraint) ||
        !__rbsp_read_bits(&r, 8U, &level_idc)) {
        return false;
    }
    if (profile_idc != 66U && profile_idc != 77U && profile_idc != 88U && profile_idc != 100U) {
        return false;
    }
    if (level_idc == 0U) {
        return false;
    }
    if (!__rbsp_read_ue(&r, &sps_id) || sps_id > 31U) {
        return false;
    }
    if (profile_idc == 100U) {
        uint32_t chroma_idc = 0U;
        if (!__rbsp_read_ue(&r, &chroma_idc) || chroma_idc > 3U) {
            return false;
        }
        if (chroma_idc == 3U && !__rbsp_read_bits(&r, 1U, &tmp)) {
            return false;
        }
        if (!__rbsp_read_ue(&r, &tmp) || tmp > 6U || !__rbsp_read_ue(&r, &tmp) || tmp > 6U ||
            !__rbsp_read_bits(&r, 1U, &tmp) || !__rbsp_read_bits(&r, 1U, &tmp)) {
            return false;
        }
        if (tmp != 0U) {
            return false;
        }
    }
    if (!__rbsp_read_ue(&r, &log2_fn) || log2_fn > 12U) {
        return false;
    }
    if (!__rbsp_read_ue(&r, &poc_type) || poc_type > 2U) {
        return false;
    }
    if (poc_type == 0U) {
        if (!__rbsp_read_ue(&r, &tmp) || tmp > 12U) {
            return false;
        }
    } else if (poc_type == 1U) {
        int32_t  sval  = 0;
        uint32_t cycle = 0U;
        if (!__rbsp_read_bits(&r, 1U, &tmp) || !__rbsp_read_se(&r, &sval) || !__rbsp_read_se(&r, &sval) ||
            !__rbsp_read_ue(&r, &cycle) || cycle > 255U) {
            return false;
        }
        for (uint32_t k = 0U; k < cycle; k++) {
            if (!__rbsp_read_se(&r, &sval)) {
                return false;
            }
        }
    }
    if (!__rbsp_read_ue(&r, &max_ref) || max_ref > 16U || !__rbsp_read_bits(&r, 1U, &gaps)) {
        return false;
    }
    if (!__rbsp_read_ue(&r, &pic_w) || pic_w > 511U || !__rbsp_read_ue(&r, &pic_h) || pic_h > 511U) {
        return false;
    }
    if (!__rbsp_read_bits(&r, 1U, &mbs_only)) {
        return false;
    }
    if (mbs_only == 0U && !__rbsp_read_bits(&r, 1U, &tmp)) {
        return false;
    }
    if (!__rbsp_read_bits(&r, 1U, &direct_8x8) || !__rbsp_read_bits(&r, 1U, &crop)) {
        return false;
    }
    if (crop != 0U) {
        for (uint8_t c = 0U; c < 4U; c++) {
            if (!__rbsp_read_ue(&r, &tmp)) {
                return false;
            }
        }
    }
    if (!__rbsp_read_bits(&r, 1U, &vui)) {
        return false;
    }
    if (vui != 0U && !__rbsp_parse_vui(&r)) {
        return false;
    }
    if (!__rbsp_check_trailing_bits(&r)) {
        return false;
    }

    *sps_id_out  = sps_id;
    *log2_fn_out = (uint8_t)log2_fn;
    return true;
}

static bool __rbsp_parse_pps(const uint8_t *nal, uint32_t len, uint32_t *pps_id_out, uint32_t *sps_id_out)
{
    H264_RBSP_READER_T r      = {nal, len, 1U, 0U, 0U, 0U};
    uint32_t           pps_id = 0U;
    uint32_t           sps_id = 0U;
    uint32_t           tmp    = 0U;
    int32_t            sval   = 0;

    if (len < 4U) {
        return false;
    }
    if (!__rbsp_read_ue(&r, &pps_id) || pps_id > 255U || !__rbsp_read_ue(&r, &sps_id) || sps_id > 31U) {
        return false;
    }
    if (!__rbsp_read_bits(&r, 2U, &tmp) || !__rbsp_read_ue(&r, &tmp) || tmp != 0U) {
        return false;
    }
    if (!__rbsp_read_ue(&r, &tmp) || tmp > 31U || !__rbsp_read_ue(&r, &tmp) || tmp > 31U) {
        return false;
    }
    if (!__rbsp_read_bits(&r, 1U, &tmp) || !__rbsp_read_bits(&r, 2U, &tmp) || tmp > 2U) {
        return false;
    }
    if (!__rbsp_read_se(&r, &sval) || sval < -26 || sval > 25 || !__rbsp_read_se(&r, &sval) || sval < -26 ||
        sval > 25 || !__rbsp_read_se(&r, &sval) || sval < -12 || sval > 12) {
        return false;
    }
    if (!__rbsp_read_bits(&r, 3U, &tmp)) {
        return false;
    }
    if (!__rbsp_check_trailing_bits(&r)) {
        return false;
    }

    *pps_id_out = pps_id;
    *sps_id_out = sps_id;
    return true;
}

static bool __rbsp_parse_idr(const uint8_t *nal, uint32_t len, const uint8_t *pps_to_log2_fn, const uint32_t *pps_mask)
{
    H264_RBSP_READER_T r          = {nal, len, 1U, 0U, 0U, 0U};
    uint32_t           first_mb   = 0U;
    uint32_t           slice_type = 0U;
    uint32_t           pps_id     = 0U;
    uint32_t           frame_num  = 0U;
    uint32_t           idr_pic_id = 0U;
    uint8_t            fn_bits;

    if (len < 4U) {
        return false;
    }
    if (!__rbsp_read_ue(&r, &first_mb)) {
        return false;
    }
    if (!__rbsp_read_ue(&r, &slice_type) || (slice_type != 2U && slice_type != 7U)) {
        return false;
    }
    if (!__rbsp_read_ue(&r, &pps_id) || pps_id > 255U) {
        return false;
    }
    if ((pps_mask[pps_id >> 5] & (1U << (pps_id & 31U))) == 0U) {
        return false;
    }
    fn_bits = (uint8_t)(pps_to_log2_fn[pps_id] + 4U);
    if (!__rbsp_read_bits(&r, fn_bits, &frame_num) || !__rbsp_read_ue(&r, &idr_pic_id) || idr_pic_id > 65535U) {
        return false;
    }
    if (r.byte_pos >= len) {
        return false;
    }
    return true;
}

static bool __annexb_has_random_access(const uint8_t *data, uint32_t len)
{
    uint32_t i                   = 0U;
    uint32_t sps_mask            = 0U;
    uint8_t  sps_log2_fn[32]     = {0};
    uint32_t pps_mask[8]         = {0};
    uint8_t  pps_to_log2_fn[256] = {0};
    bool     valid_idr           = false;

    while (i + 3U <= len) {
        uint32_t start_len;

        if (data[i] == 0U && data[i + 1U] == 0U && data[i + 2U] == 1U) {
            start_len = 3U;
        } else if (i + 4U <= len && data[i] == 0U && data[i + 1U] == 0U && data[i + 2U] == 0U && data[i + 3U] == 1U) {
            start_len = 4U;
        } else {
            i++;
            continue;
        }

        {
            uint32_t nal_pos = i + start_len;

            if (nal_pos >= len) {
                break;
            }

            {
                uint8_t  nal_hdr  = data[nal_pos];
                uint8_t  nal_type = nal_hdr & 0x1FU;
                uint32_t nal_end  = len;
                uint32_t scan     = nal_pos + 1U;

                while (scan + 3U <= len) {
                    if (data[scan] == 0U && data[scan + 1U] == 0U && data[scan + 2U] == 1U) {
                        nal_end = scan;
                        break;
                    }
                    if (scan + 4U <= len && data[scan] == 0U && data[scan + 1U] == 0U && data[scan + 2U] == 0U &&
                        data[scan + 3U] == 1U) {
                        nal_end = scan;
                        break;
                    }
                    scan++;
                }

                if ((nal_hdr & 0x80U) != 0U) {
                    return false;
                }

                {
                    uint32_t nal_bytes = nal_end - nal_pos;

                    if (nal_type == 7U) {
                        uint32_t sps_id  = 0U;
                        uint8_t  log2_fn = 0U;
                        if (__rbsp_parse_sps(&data[nal_pos], nal_bytes, &sps_id, &log2_fn)) {
                            sps_mask |= (1U << sps_id);
                            sps_log2_fn[sps_id] = log2_fn;
                        }
                    } else if (nal_type == 8U) {
                        uint32_t pps_id = 0U;
                        uint32_t sps_id = 0U;
                        if (__rbsp_parse_pps(&data[nal_pos], nal_bytes, &pps_id, &sps_id) &&
                            ((sps_mask & (1U << sps_id)) != 0U)) {
                            pps_mask[pps_id >> 5] |= (1U << (pps_id & 31U));
                            pps_to_log2_fn[pps_id] = sps_log2_fn[sps_id];
                        }
                    } else if (nal_type == 5U) {
                        if (__rbsp_parse_idr(&data[nal_pos], nal_bytes, pps_to_log2_fn, pps_mask)) {
                            valid_idr = true;
                        }
                    }
                }

                i = (nal_end > i) ? nal_end : (i + 1U);
            }
        }
    }

    return valid_idr;
}

static void __annexb_scan_nals(TDD_MIPI_CSI_DEV_T *dev, const uint8_t *data, uint32_t len, bool *has_idr,
                               bool *only_param_sets)
{
    uint32_t i         = 0U;
    uint32_t cache_len = 0U;
    bool     saw_param = false;
    bool     saw_other = false;
    bool     saw_idr   = false;
    uint8_t  tmp[MIPI_CSI_SPS_PPS_CACHE_MAX];

    while (i + 3U <= len) {
        uint32_t start_len;
        if (data[i] == 0U && data[i + 1U] == 0U && data[i + 2U] == 1U) {
            start_len = 3U;
        } else if (i + 4U <= len && data[i] == 0U && data[i + 1U] == 0U && data[i + 2U] == 0U && data[i + 3U] == 1U) {
            start_len = 4U;
        } else {
            i++;
            continue;
        }

        uint32_t nal_pos = i + start_len;
        if (nal_pos >= len) {
            break;
        }

        uint32_t nal_end = len;
        uint32_t scan    = nal_pos + 1U;
        while (scan + 3U <= len) {
            if (data[scan] == 0U && data[scan + 1U] == 0U && data[scan + 2U] == 1U) {
                nal_end = scan;
                break;
            }
            if (scan + 4U <= len && data[scan] == 0U && data[scan + 1U] == 0U && data[scan + 2U] == 0U &&
                data[scan + 3U] == 1U) {
                nal_end = scan;
                break;
            }
            scan++;
        }

        uint8_t  nal_type  = data[nal_pos] & 0x1FU;
        uint32_t full_size = nal_end - i;
        if (nal_type == 7U || nal_type == 8U) {
            saw_param = true;
            if (cache_len + full_size <= MIPI_CSI_SPS_PPS_CACHE_MAX) {
                memcpy(tmp + cache_len, data + i, full_size);
                cache_len += full_size;
            }
        } else {
            saw_other = true;
            if (nal_type == 5U) {
                saw_idr = true;
            }
        }

        i = (nal_end > i) ? nal_end : (i + 1U);
    }

    if (saw_param && cache_len > 0U) {
        memcpy(dev->sps_pps_cache, tmp, cache_len);
        dev->sps_pps_len = cache_len;
    }

    *has_idr         = saw_idr;
    *only_param_sets = (saw_param && !saw_other);
}

static void __tdd_mipi_csi_h264_handle(TDD_MIPI_CSI_DEV_T *dev, const TUYA_MEDIA_BUF_T *buf)
{
    TDD_CAMERA_FRAME_T *tdd_frame = NULL;
    uint32_t            drops_at_start;
    uint32_t            fmt;
    uint16_t            width;
    uint16_t            height;
    bool                was_waiting;
    bool                random_access;
    bool                has_idr         = false;
    bool                only_param_sets = false;
    uint32_t            prefix_len      = 0U;
    uint32_t            total_len;
    OPERATE_RET         rt;

    {
        uint32_t irq_mask = tkl_system_enter_critical();
        drops_at_start    = dev->push_drop_seq;
        was_waiting       = dev->wait_random_access;
        tkl_system_exit_critical(irq_mask);
    }

    if (buf == NULL || buf->buffer == NULL || buf->length == 0U || buf->width == 0U || buf->height == 0U) {
        __mipi_csi_mark_drop(dev);
        __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
        return;
    }

    fmt = (uint32_t)buf->format;
    if (fmt == (uint32_t)TUYA_FRAME_FMT_H264_I || fmt == (uint32_t)TUYA_FRAME_FMT_H264_P) {
        fmt = (uint32_t)TUYA_FRAME_FMT_H264;
    }
    if (fmt != (uint32_t)TUYA_FRAME_FMT_H264) {
        __mipi_csi_mark_drop(dev);
        __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
        return;
    }

    width  = buf->width;
    height = buf->height;
    if ((width & 1U) != 0U || (height & 1U) != 0U) {
        __mipi_csi_mark_drop(dev);
        __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
        return;
    }

    __annexb_scan_nals(dev, buf->buffer, buf->length, &has_idr, &only_param_sets);
    if (only_param_sets) {
        __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
        return;
    }

    random_access = __annexb_has_random_access(buf->buffer, buf->length);
    if (!random_access && has_idr && dev->sps_pps_len > 0U) {
        prefix_len = dev->sps_pps_len;
    }

    if (was_waiting && !random_access && prefix_len == 0U) {
        __mipi_csi_mark_drop(dev);
        __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
        return;
    }

    total_len = prefix_len + buf->length;
    tdd_frame = tdl_camera_create_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, TUYA_FRAME_FMT_H264);
    if (tdd_frame == NULL || tdd_frame->frame.data == NULL || total_len > tdd_frame->frame.data_len) {
        if (tdd_frame != NULL) {
            tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
        }
        __mipi_csi_mark_drop(dev);
        __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
        return;
    }

    if (prefix_len > 0U) {
        memcpy(tdd_frame->frame.data, dev->sps_pps_cache, prefix_len);
    }
    memcpy(tdd_frame->frame.data + prefix_len, buf->buffer, buf->length);

    if (prefix_len > 0U) {
        random_access = __annexb_has_random_access(tdd_frame->frame.data, total_len);
        if (was_waiting && !random_access) {
            tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
            __mipi_csi_mark_drop(dev);
            __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
            return;
        }
    }

    tdd_frame->frame.fmt             = TUYA_FRAME_FMT_H264;
    tdd_frame->frame.width           = width;
    tdd_frame->frame.height          = height;
    tdd_frame->frame.data_len        = total_len;
    tdd_frame->frame.total_frame_len = total_len;
    tdd_frame->frame.is_i_frame      = random_access ? 1 : 0;
    tdd_frame->frame.is_complete     = 1;
    tdd_frame->frame.id              = (uint16_t)__atomic_add_fetch(&dev->enc_frame_id, 1U, __ATOMIC_RELAXED);

    rt = tdl_camera_try_post_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
    if (rt != OPRT_OK) {
        tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
        __mipi_csi_mark_drop(dev);
    } else if (was_waiting && random_access) {
        uint32_t irq_mask = tkl_system_enter_critical();
        if (dev->push_drop_seq == drops_at_start) {
            dev->wait_random_access = false;
            dev->need_idr           = false;
        }
        tkl_system_exit_critical(irq_mask);
    }

    __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
}

static void __tdd_mipi_csi_h264_cb(const TUYA_MEDIA_BUF_T *buf)
{
    TDD_MIPI_CSI_DEV_T *dev = sg_active_owner;

    if (dev == NULL) {
        return;
    }

    __atomic_add_fetch(&dev->in_flight_push_cbs, 1U, __ATOMIC_ACQ_REL);
    __tdd_mipi_csi_h264_handle(dev, buf);
    __atomic_sub_fetch(&dev->in_flight_push_cbs, 1U, __ATOMIC_ACQ_REL);
}

static void __tdd_mipi_csi_jpeg_handle(TDD_MIPI_CSI_DEV_T *dev, const TUYA_MEDIA_BUF_T *buf)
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

    rt = tdl_camera_try_post_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
    if (rt != OPRT_OK) {
        tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
    }

    __mipi_csi_defer_free(dev, (TUYA_MEDIA_BUF_T *)buf);
}

static void __tdd_mipi_csi_jpeg_cb(const TUYA_MEDIA_BUF_T *buf)
{
    TDD_MIPI_CSI_DEV_T *dev = sg_active_owner;

    if (dev == NULL) {
        return;
    }

    __atomic_add_fetch(&dev->in_flight_push_cbs, 1U, __ATOMIC_ACQ_REL);
    __tdd_mipi_csi_jpeg_handle(dev, buf);
    __atomic_sub_fetch(&dev->in_flight_push_cbs, 1U, __ATOMIC_ACQ_REL);
}

static void __tdd_mipi_csi_deliver_raw(TDD_MIPI_CSI_DEV_T *dev, TUYA_MEDIA_BUF_T *buf)
{
    TDD_CAMERA_FRAME_T *tdd_frame = NULL;
    uint64_t            src_bytes;
    uint64_t            dst_bytes;
    uint16_t            width;
    uint16_t            height;

    if (buf->buffer == NULL || buf->width == 0U || buf->height == 0U) {
        return;
    }

    width  = buf->width;
    height = buf->height;
    if ((width & 1U) != 0U || (height & 1U) != 0U) {
        return;
    }

    switch (buf->format) {
    case TUYA_FRAME_FMT_YUV420:
    case TUYA_FRAME_FMT_NV12:
        src_bytes = (uint64_t)width * height * 3U / 2U;
        break;
    case TUYA_FRAME_FMT_YUV422:
    case TUYA_FRAME_FMT_YUYV:
        src_bytes = (uint64_t)width * height * 2U;
        break;
    default:
        return;
    }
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

    if (buf->format == TUYA_FRAME_FMT_YUV420) {
        __yuv420_to_yuyv(buf->buffer, tdd_frame->frame.data, width, height);
    } else if (buf->format == TUYA_FRAME_FMT_NV12) {
        __nv12_to_yuyv(buf->buffer, tdd_frame->frame.data, width, height);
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

    if (tdl_camera_try_post_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame) != OPRT_OK) {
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
        uint32_t now = (uint32_t)tal_system_get_millisecond();

        __mipi_csi_drain_free(dev);

        if ((uint32_t)(now - dev->last_idr_ms) >= MIPI_CSI_IDR_RETRY_MS) {
            bool     do_idr   = false;
            uint32_t irq_mask = tkl_system_enter_critical();
            if (dev->need_idr) {
                dev->need_idr = false;
                do_idr        = true;
            }
            tkl_system_exit_critical(irq_mask);

            if (do_idr) {
                bool allowed = false;

                tal_mutex_lock(dev->dev_lock);
                allowed = (dev->state == MIPI_CSI_ST_RUNNING && dev->enc_enabled);
                if (allowed && tkl_mipi_csi_force_idr() != OPRT_OK) {
                    allowed = false;
                }
                tal_mutex_unlock(dev->dev_lock);

                dev->last_idr_ms = now;
                if (!allowed && !dev->recover_stop) {
                    irq_mask      = tkl_system_enter_critical();
                    dev->need_idr = true;
                    tkl_system_exit_critical(irq_mask);
                }
            }
        }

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
    uint64_t raw_bytes;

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
        if (raw_bits != (uint32_t)TDL_CAMERA_FMT_YUV422 || (raw_bits & (uint32_t)dev->cfg.supported_raw_fmts) == 0U) {
            return OPRT_NOT_SUPPORTED;
        }
    }

    if (enc_bits != 0U) {
        if ((enc_bits != (uint32_t)TDL_CAMERA_FMT_H264 && enc_bits != (uint32_t)TDL_CAMERA_FMT_JPEG) ||
            (enc_bits & (uint32_t)dev->cfg.supported_enc_fmts) == 0U) {
            return OPRT_NOT_SUPPORTED;
        }
    }

    if (raw_bits != 0U && enc_bits != 0U && !dev->cfg.allow_dual_stream) {
        return OPRT_NOT_SUPPORTED;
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

    raw_bytes = (uint64_t)cfg->width * cfg->height * MIPI_CSI_RAW_PIXEL_BYTES;
    if (raw_bytes > dev->cfg.raw_max_frame_bytes) {
        return OPRT_BUFFER_NOT_ENOUGH;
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
    if (dev->enc_enabled) {
        outputs[output_num].channel = TUYA_CAMERA_FRAME_CHANNEL_3;
        outputs[output_num].width   = cfg->width;
        outputs[output_num].height  = cfg->height;
        outputs[output_num].format  = dev->enc_fmt;
        outputs[output_num].gop     = (dev->enc_fmt == TUYA_FRAME_FMT_H264) ? dev->cfg.h264_gop : 0U;
        outputs[output_num].level   = (dev->enc_fmt == TUYA_FRAME_FMT_H264)
                                          ? dev->cfg.h264_level
                                          : (TUYA_ENCODE_BITRATE_LEVEL_E)0;
        outputs[output_num].cb      = (dev->enc_fmt == TUYA_FRAME_FMT_H264) ? __tdd_mipi_csi_h264_cb
                                                                           : __tdd_mipi_csi_jpeg_cb;
        outputs[output_num].arg     = dev;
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
    dev->enc_fmt            = (enc_bits == (uint32_t)TDL_CAMERA_FMT_JPEG) ? TUYA_FRAME_FMT_JPEG : TUYA_FRAME_FMT_H264;
    dev->frame_id           = 0;
    dev->enc_frame_id       = 0;
    dev->pull_stop          = false;
    dev->recover_stop       = false;
    dev->in_flight_push_cbs = 0;
    dev->push_drop_seq      = 0;
    dev->last_idr_ms        = 0;
    dev->need_idr           = dev->enc_enabled && dev->enc_fmt == TUYA_FRAME_FMT_H264;
    dev->wait_random_access = dev->need_idr;
    dev->sps_pps_len        = 0U;

    rt = __mipi_csi_start(dev, cfg);
    if (rt != OPRT_OK) {
        OPERATE_RET rollback = __mipi_csi_stop_stages(dev);

        tal_mutex_lock(sg_owner_lock);
        tal_mutex_lock(dev->dev_lock);
        if (rollback == OPRT_OK) {
            dev->state      = MIPI_CSI_ST_CLOSED;
            sg_active_owner = NULL;
        } else {
            dev->state = MIPI_CSI_ST_STOPPING;
        }
        tal_mutex_unlock(dev->dev_lock);
        tal_mutex_unlock(sg_owner_lock);

        if (rollback == OPRT_OK) {
            __mipi_csi_release_session_sems(dev);
        }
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

    rt = __mipi_csi_stop_stages(dev);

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

    if (rt == OPRT_OK) {
        __mipi_csi_release_session_sems(dev);
    }

    return rt;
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

static OPERATE_RET __tdd_mipi_csi_force_idr(TDD_CAMERA_DEV_HANDLE_T device)
{
    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)device;
    OPERATE_RET         rt  = OPRT_RESOURCE_NOT_READY;

    if (dev == NULL) {
        return OPRT_INVALID_PARM;
    }

    tal_mutex_lock(dev->dev_lock);
    if (dev->state == MIPI_CSI_ST_RUNNING && dev->enc_enabled) {
        rt = tkl_mipi_csi_force_idr();
    }
    tal_mutex_unlock(dev->dev_lock);

    return rt;
}

static OPERATE_RET __tdd_mipi_csi_set_mirror_flip(TDD_CAMERA_DEV_HANDLE_T device, bool hmirror, bool vflip)
{
    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)device;
    OPERATE_RET         rt  = OPRT_RESOURCE_NOT_READY;

    if (dev == NULL) {
        return OPRT_INVALID_PARM;
    }

    tal_mutex_lock(dev->dev_lock);
    if (dev->state == MIPI_CSI_ST_RUNNING) {
        rt = tkl_mipi_csi_set_mirror_flip((BOOL_T)hmirror, (BOOL_T)vflip);
        if (rt == OPRT_OK) {
            dev->cfg.mirror = hmirror;
            dev->cfg.flip   = vflip;
        }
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
    uint64_t                  bytes;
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

    if (dev->cfg.supported_raw_fmts == 0) {
        dev->cfg.supported_raw_fmts = TDL_CAMERA_FMT_YUV422;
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
    if (dev->cfg.raw_max_frame_bytes == 0) {
        bytes                        = (uint64_t)dev->cfg.max_width * dev->cfg.max_height * MIPI_CSI_RAW_PIXEL_BYTES;
        dev->cfg.raw_max_frame_bytes = (bytes > UINT32_MAX) ? UINT32_MAX : (uint32_t)bytes;
    }
    if (dev->cfg.supported_enc_fmts != 0 && dev->cfg.encoded_max_au_bytes == 0) {
        bytes                         = (uint64_t)dev->cfg.max_width * dev->cfg.max_height / 2U;
        dev->cfg.encoded_max_au_bytes = (bytes == 0 || bytes > UINT32_MAX) ? UINT32_MAX : (uint32_t)bytes;
    }

    dev->state = MIPI_CSI_ST_CLOSED;
    rt         = tal_mutex_create_init(&dev->dev_lock);
    if (rt != OPRT_OK) {
        tal_free(dev);
        return rt;
    }

    memset(&intfs, 0, sizeof(intfs));
    intfs.open            = __tdd_mipi_csi_open;
    intfs.close           = __tdd_mipi_csi_close;
    intfs.set_bitrate     = __tdd_mipi_csi_set_bitrate;
    intfs.force_idr       = __tdd_mipi_csi_force_idr;
    intfs.set_mirror_flip = __tdd_mipi_csi_set_mirror_flip;

    memset(&dev_info, 0, sizeof(dev_info));
    dev_info.type               = TDL_CAMERA_MIPI_CSI;
    dev_info.max_fps            = dev->cfg.max_fps;
    dev_info.max_width          = dev->cfg.max_width;
    dev_info.max_height         = dev->cfg.max_height;
    dev_info.supported_raw_fmts = dev->cfg.supported_raw_fmts;
    dev_info.supported_enc_fmts = dev->cfg.supported_enc_fmts;
    dev_info.supported_fmts =
        (TDL_CAMERA_FMT_E)((uint32_t)dev->cfg.supported_raw_fmts | (uint32_t)dev->cfg.supported_enc_fmts);
    dev_info.allow_dual_stream    = dev->cfg.allow_dual_stream;
    dev_info.raw_max_frame_bytes  = dev->cfg.raw_max_frame_bytes;
    dev_info.encoded_max_au_bytes = dev->cfg.encoded_max_au_bytes;
    dev_info.yuv_order            = TUYA_YUV422_YUYV;

    rt = tdl_camera_device_register(name, (TDD_CAMERA_DEV_HANDLE_T)dev, &intfs, &dev_info);
    if (rt != OPRT_OK) {
        tal_mutex_release(dev->dev_lock);
        tal_free(dev);
        return rt;
    }

    return OPRT_OK;
}

#endif /* ENABLE_MIPI_CSI */
