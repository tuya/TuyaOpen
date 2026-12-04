/**
 * @file tdd_camera_mipi_csi.c
 * @brief TDD MIPI-CSI camera driver bridging tkl_mipi_csi ch1 pull stream into TDL camera pool.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"

#if defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)

#include "tkl_mipi_csi.h"
#include "tdd_camera_mipi_csi.h"

#define MIPI_CSI_PULL_TASK_STACK 4096U
#define MIPI_CSI_PULL_TASK_PRIO  THREAD_PRIO_1
#define MIPI_CSI_GET_TIMEOUT_MS  1000U

typedef struct {
    TDD_CAMERA_MIPI_CSI_CFG_T cfg;
    THREAD_HANDLE             pull_thread;
    SEM_HANDLE                exit_sem;
    volatile bool             running;
    uint16_t                  frame_id;
} TDD_MIPI_CSI_DEV_T;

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

static void __tdd_mipi_csi_event_cb(TUYA_CAMERA_EVENT_E event, VOID_T *arg)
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

static void __tdd_mipi_csi_pull_task(void *arg)
{
    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)arg;

    while (dev->running) {
        TUYA_MEDIA_BUF_T *media_buf = NULL;
        OPERATE_RET       rt = tkl_mipi_csi_get_frame(TUYA_CAMERA_FRAME_CHANNEL_1, &media_buf, MIPI_CSI_GET_TIMEOUT_MS);
        if (rt != OPRT_OK || media_buf == NULL) {
            continue;
        }

        if (media_buf->buffer != NULL && media_buf->width > 0U && media_buf->height > 0U) {
            TDD_CAMERA_FRAME_T *tdd_frame =
                tdl_camera_create_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, TUYA_FRAME_FMT_YUV422);
            if (tdd_frame != NULL && tdd_frame->frame.data != NULL) {
                uint16_t w        = media_buf->width;
                uint16_t h        = media_buf->height;
                uint32_t out_size = (uint32_t)w * h * 2U;

                if (tdd_frame->frame.data_len >= out_size) {
                    if (media_buf->format == TUYA_FRAME_FMT_YUYV || media_buf->format == TUYA_FRAME_FMT_YUV422) {
                        memcpy(tdd_frame->frame.data, media_buf->buffer, out_size);
                    } else if (media_buf->format == TUYA_FRAME_FMT_NV12) {
                        __nv12_to_yuyv(media_buf->buffer, tdd_frame->frame.data, w, h);
                    } else {
                        __yuv420_to_yuyv(media_buf->buffer, tdd_frame->frame.data, w, h);
                    }
                    tdd_frame->frame.fmt         = TUYA_FRAME_FMT_YUV422;
                    tdd_frame->frame.width       = w;
                    tdd_frame->frame.height      = h;
                    tdd_frame->frame.data_len    = out_size;
                    tdd_frame->frame.is_complete = 1;
                    tdd_frame->frame.id          = ++dev->frame_id;
                    if (dev->frame_id == 1U) {
                        PR_NOTICE("mipi csi first frame: %ux%u len=%u", w, h, out_size);
                    }

                    if (tdl_camera_post_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame) != OPRT_OK) {
                        tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
                    }
                } else {
                    tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)dev, tdd_frame);
                }
            }
        }

        if (media_buf->free_cb != NULL) {
            media_buf->free_cb(media_buf);
        }
    }

    tal_semaphore_post(dev->exit_sem);
}

static OPERATE_RET __tdd_mipi_csi_open(TDD_CAMERA_DEV_HANDLE_T device, TDD_CAMERA_OPEN_CFG_T *cfg)
{
    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)device;
    if (dev == NULL || cfg == NULL) {
        return OPRT_INVALID_PARM;
    }

    if (cfg->out_fmt != TDL_CAMERA_FMT_YUV422) {
        PR_ERR("mipi csi only supports TDL_CAMERA_FMT_YUV422 output (got 0x%x)", cfg->out_fmt);
        return OPRT_NOT_SUPPORTED;
    }

    TUYA_MEDIA_OUTPUT_CFG_T outputs[1];
    memset(outputs, 0, sizeof(outputs));
    outputs[0].channel = TUYA_CAMERA_FRAME_CHANNEL_1;
    outputs[0].width   = cfg->width;
    outputs[0].height  = cfg->height;
    outputs[0].format  = dev->cfg.pull_fmt ? dev->cfg.pull_fmt : TUYA_FRAME_FMT_YUV420;
    outputs[0].cb      = NULL;
    outputs[0].arg     = NULL;

    TUYA_MIPI_CSI_BASE_CFG_T csi_cfg;
    memset(&csi_cfg, 0, sizeof(csi_cfg));
    csi_cfg.sensor_cfg.width  = dev->cfg.sensor_cfg.width ? dev->cfg.sensor_cfg.width : cfg->width;
    csi_cfg.sensor_cfg.height = dev->cfg.sensor_cfg.height ? dev->cfg.sensor_cfg.height : cfg->height;
    csi_cfg.sensor_cfg.fps    = (UINT8_T)cfg->fps;
    csi_cfg.sensor_cfg.format = dev->cfg.sensor_cfg.format ? dev->cfg.sensor_cfg.format : TUYA_FRAME_FMT_YUV420;
    csi_cfg.output_num        = 1U;
    csi_cfg.outputs           = outputs;
    csi_cfg.event_cb          = __tdd_mipi_csi_event_cb;
    csi_cfg.event_arg         = dev;

    OPERATE_RET rt = tkl_mipi_csi_init(&csi_cfg);
    if (rt != OPRT_OK) {
        PR_ERR("tkl_mipi_csi_init failed: %d", rt);
        return rt;
    }

    if (dev->cfg.mirror || dev->cfg.flip) {
        (void)tkl_mipi_csi_set_mirror_flip((BOOL_T)dev->cfg.mirror, (BOOL_T)dev->cfg.flip);
    }

    rt = tkl_mipi_csi_start();
    if (rt != OPRT_OK) {
        PR_ERR("tkl_mipi_csi_start failed: %d", rt);
        tkl_mipi_csi_deinit();
        return rt;
    }

    if (dev->exit_sem == NULL) {
        rt = tal_semaphore_create_init(&dev->exit_sem, 0, 1);
        if (rt != OPRT_OK) {
            tkl_mipi_csi_stop();
            tkl_mipi_csi_deinit();
            return rt;
        }
    }

    dev->frame_id = 0U;
    dev->running  = true;

    THREAD_CFG_T th_cfg = {
        .thrdname   = "mipi_csi_pull",
        .stackDepth = MIPI_CSI_PULL_TASK_STACK,
        .priority   = MIPI_CSI_PULL_TASK_PRIO,
    };
    rt = tal_thread_create_and_start(&dev->pull_thread, NULL, NULL, __tdd_mipi_csi_pull_task, dev, &th_cfg);
    if (rt != OPRT_OK) {
        dev->running = false;
        tkl_mipi_csi_stop();
        tkl_mipi_csi_deinit();
        return rt;
    }

    PR_NOTICE("tdd_camera_mipi_csi open ok: %ux%u@%ufps", cfg->width, cfg->height, cfg->fps);
    return OPRT_OK;
}

static OPERATE_RET __tdd_mipi_csi_close(TDD_CAMERA_DEV_HANDLE_T device)
{
    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)device;
    if (dev == NULL) {
        return OPRT_INVALID_PARM;
    }

    if (dev->running) {
        dev->running = false;
        tkl_mipi_csi_stop();
        if (dev->exit_sem != NULL) {
            tal_semaphore_wait(dev->exit_sem, 3000);
        }
        if (dev->pull_thread != NULL) {
            tal_thread_delete(dev->pull_thread);
            dev->pull_thread = NULL;
        }
    }

    return tkl_mipi_csi_deinit();
}

OPERATE_RET tdd_camera_mipi_csi_register(char *name, const TDD_CAMERA_MIPI_CSI_CFG_T *cfg)
{
    if (name == NULL || cfg == NULL) {
        return OPRT_INVALID_PARM;
    }

    TDD_MIPI_CSI_DEV_T *dev = (TDD_MIPI_CSI_DEV_T *)tal_malloc(sizeof(TDD_MIPI_CSI_DEV_T));
    if (dev == NULL) {
        return OPRT_MALLOC_FAILED;
    }

    memset(dev, 0, sizeof(*dev));
    dev->cfg = *cfg;

    TDD_CAMERA_INTFS_T intfs = {
        .open  = __tdd_mipi_csi_open,
        .close = __tdd_mipi_csi_close,
    };

    TDD_CAMERA_DEV_INFO_T dev_info = {
        .type           = TDL_CAMERA_MIPI_CSI,
        .max_fps        = cfg->max_fps ? cfg->max_fps : cfg->sensor_cfg.fps,
        .max_width      = cfg->max_width ? cfg->max_width : cfg->sensor_cfg.width,
        .max_height     = cfg->max_height ? cfg->max_height : cfg->sensor_cfg.height,
        .supported_fmts = TDL_CAMERA_FMT_YUV422,
        .yuv_order      = TUYA_YUV422_YUYV,
    };

    OPERATE_RET rt = tdl_camera_device_register(name, (TDD_CAMERA_DEV_HANDLE_T)dev, &intfs, &dev_info);
    if (rt != OPRT_OK) {
        tal_free(dev);
    }
    return rt;
}

#endif /* ENABLE_MIPI_CSI */
