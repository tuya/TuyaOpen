/**
 * @file tdd_display_mipi.c
 * @brief TDD MIPI-DSI display bus driver built on top of standard tkl_mipi_dsi.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"

#if defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)

#include "tkl_gpio.h"
#include "tkl_mipi_dsi.h"
#include "tdd_display_mipi.h"

/***********************************************************
************************macro define************************
***********************************************************/
#define MIPI_MAX_INFLIGHT_SLOTS 8U

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef struct {
    void                  *buffer;
    TDL_DISP_FRAME_BUFF_T *tdl_fb;
    bool                   used;
} TDD_MIPI_INFLIGHT_SLOT_T;

typedef struct {
    TDD_DISP_MIPI_CFG_T cfg;
    bool                is_opened;
} TDD_MIPI_DEV_T;

/***********************************************************
***********************variable define**********************
***********************************************************/
static TDD_MIPI_INFLIGHT_SLOT_T sg_inflight[MIPI_MAX_INFLIGHT_SLOTS];
static MUTEX_HANDLE             sg_inflight_mutex = NULL;

/***********************************************************
***********************function define**********************
***********************************************************/
static void __tdd_mipi_free_cb(void *frame_buff)
{
    TDL_DISP_FRAME_BUFF_T *tdl_fb = NULL;

    if (frame_buff == NULL) {
        return;
    }

    if (sg_inflight_mutex != NULL) {
        tal_mutex_lock(sg_inflight_mutex);
    }
    for (uint32_t i = 0; i < MIPI_MAX_INFLIGHT_SLOTS; i++) {
        if (sg_inflight[i].used && sg_inflight[i].buffer == frame_buff) {
            tdl_fb                = sg_inflight[i].tdl_fb;
            sg_inflight[i].used   = false;
            sg_inflight[i].buffer = NULL;
            sg_inflight[i].tdl_fb = NULL;
            break;
        }
    }
    if (sg_inflight_mutex != NULL) {
        tal_mutex_unlock(sg_inflight_mutex);
    }

    if (tdl_fb != NULL && tdl_fb->free_cb != NULL) {
        tdl_fb->free_cb(tdl_fb);
    }
}

static void __tdd_mipi_reset_panel(const TDD_DISP_MIPI_CFG_T *cfg)
{
    if (cfg->reset.pin >= TUYA_GPIO_NUM_MAX) {
        return;
    }

    TUYA_GPIO_BASE_CFG_T gpio_cfg = {
        .mode   = TUYA_GPIO_PUSH_PULL,
        .direct = TUYA_GPIO_OUTPUT,
        .level  = (cfg->reset.active_level == TUYA_GPIO_LEVEL_LOW) ? TUYA_GPIO_LEVEL_HIGH : TUYA_GPIO_LEVEL_LOW,
    };
    tkl_gpio_init(cfg->reset.pin, &gpio_cfg);

    uint16_t d0 = cfg->reset_delay_ms[0] ? cfg->reset_delay_ms[0] : 10;
    uint16_t d1 = cfg->reset_delay_ms[1] ? cfg->reset_delay_ms[1] : 10;
    uint16_t d2 = cfg->reset_delay_ms[2] ? cfg->reset_delay_ms[2] : 20;

    TUYA_GPIO_LEVEL_E inactive =
        (cfg->reset.active_level == TUYA_GPIO_LEVEL_LOW) ? TUYA_GPIO_LEVEL_HIGH : TUYA_GPIO_LEVEL_LOW;

    tkl_gpio_write(cfg->reset.pin, inactive);
    tal_system_sleep(d0);
    tkl_gpio_write(cfg->reset.pin, cfg->reset.active_level);
    tal_system_sleep(d1);
    tkl_gpio_write(cfg->reset.pin, inactive);
    tal_system_sleep(d2);
}

static OPERATE_RET __tdd_disp_mipi_open(TDD_DISP_DEV_HANDLE_T device)
{
    OPERATE_RET     rt  = OPRT_OK;
    TDD_MIPI_DEV_T *dev = (TDD_MIPI_DEV_T *)device;

    if (dev == NULL) {
        return OPRT_INVALID_PARM;
    }

    if (sg_inflight_mutex == NULL) {
        rt = tal_mutex_create_init(&sg_inflight_mutex);
        if (rt != OPRT_OK) {
            return rt;
        }
    }

    rt = tkl_mipi_dsi_set_input_mode((BOOL_T)dev->cfg.input_decompress);
    if (rt != OPRT_OK && (rt != OPRT_NOT_SUPPORTED || dev->cfg.input_decompress)) {
        PR_ERR("tkl_mipi_dsi_set_input_mode failed: %d", rt);
        return rt;
    }

    PR_NOTICE("tdd_disp_mipi open: %ux%u lanes=%u fmt=%d cmds=%u", dev->cfg.cfg.width, dev->cfg.cfg.height,
              dev->cfg.cfg.n_lanes, dev->cfg.cfg.pixel_fmt, dev->cfg.init_cmds_num);

    rt = tkl_mipi_dsi_init(&dev->cfg.cfg);
    if (rt != OPRT_OK) {
        PR_ERR("tkl_mipi_dsi_init failed: %d", rt);
        return rt;
    }

    __tdd_mipi_reset_panel(&dev->cfg);

    for (uint16_t i = 0; i < dev->cfg.init_cmds_num; i++) {
        const TDD_DISP_MIPI_INIT_CMD_T *c = &dev->cfg.init_cmds[i];
        if (c->cmd == 0) {
            if (c->delay_ms > 0) {
                tal_system_sleep(c->delay_ms);
            }
            continue;
        }

        rt = tkl_mipi_dsi_tx_cmd(c->cmd, c->data, c->len);
        if (rt != OPRT_OK) {
            PR_ERR("tkl_mipi_dsi_tx_cmd(0x%02x) failed: %d", c->cmd, rt);
            tkl_mipi_dsi_deinit();
            return rt;
        }
        if (c->delay_ms > 0) {
            tal_system_sleep(c->delay_ms);
        }
    }

    dev->is_opened = true;
    PR_NOTICE("tdd_disp_mipi open done");
    return OPRT_OK;
}

static OPERATE_RET __tdd_disp_mipi_flush(TDD_DISP_DEV_HANDLE_T device, TDL_DISP_FRAME_BUFF_T *frame_buff)
{
    TDD_MIPI_DEV_T            *dev = (TDD_MIPI_DEV_T *)device;
    tkl_mipi_dsi_flush_frame_t tkl_frame;
    OPERATE_RET                rt;
    int                        slot_idx = -1;

    if (dev == NULL || frame_buff == NULL || frame_buff->frame == NULL) {
        if (frame_buff != NULL && frame_buff->free_cb != NULL) {
            frame_buff->free_cb(frame_buff);
        }
        return OPRT_INVALID_PARM;
    }

    if (!dev->is_opened) {
        return OPRT_RESOURCE_NOT_READY;
    }

    memset(&tkl_frame, 0, sizeof(tkl_frame));
    tkl_frame.buffer = frame_buff->frame;

    if (frame_buff->free_cb != NULL) {
        tal_mutex_lock(sg_inflight_mutex);
        for (uint32_t i = 0; i < MIPI_MAX_INFLIGHT_SLOTS; i++) {
            if (!sg_inflight[i].used) {
                sg_inflight[i].used   = true;
                sg_inflight[i].buffer = frame_buff->frame;
                sg_inflight[i].tdl_fb = frame_buff;
                slot_idx              = (int)i;
                break;
            }
        }
        tal_mutex_unlock(sg_inflight_mutex);

        if (slot_idx < 0) {
            frame_buff->free_cb(frame_buff);
            return OPRT_EXCEED_UPPER_LIMIT;
        }
        tkl_frame.free_cb = __tdd_mipi_free_cb;
    }

    rt = tkl_mipi_dsi_flush(&tkl_frame);
    if (rt != OPRT_OK && slot_idx >= 0 && (rt == OPRT_INVALID_PARM || rt == OPRT_RESOURCE_NOT_READY)) {
        tal_mutex_lock(sg_inflight_mutex);
        sg_inflight[slot_idx].used   = false;
        sg_inflight[slot_idx].buffer = NULL;
        sg_inflight[slot_idx].tdl_fb = NULL;
        tal_mutex_unlock(sg_inflight_mutex);

        if (rt != OPRT_RESOURCE_NOT_READY && frame_buff->free_cb != NULL) {
            frame_buff->free_cb(frame_buff);
        }
    }

    return rt;
}

static OPERATE_RET __tdd_disp_mipi_close(TDD_DISP_DEV_HANDLE_T device)
{
    TDD_MIPI_DEV_T *dev = (TDD_MIPI_DEV_T *)device;

    if (dev == NULL) {
        return OPRT_INVALID_PARM;
    }

    dev->is_opened = false;
    return tkl_mipi_dsi_deinit();
}

OPERATE_RET tdd_disp_mipi_device_register(char *name, const TDD_DISP_MIPI_CFG_T *mipi)
{
    if (name == NULL || mipi == NULL) {
        return OPRT_INVALID_PARM;
    }

    TDD_MIPI_DEV_T *dev = (TDD_MIPI_DEV_T *)tal_malloc(sizeof(TDD_MIPI_DEV_T));
    if (dev == NULL) {
        return OPRT_MALLOC_FAILED;
    }

    memset(dev, 0, sizeof(*dev));
    dev->cfg       = *mipi;
    dev->is_opened = false;

    TDD_DISP_INTFS_T intfs = {
        .open  = __tdd_disp_mipi_open,
        .flush = __tdd_disp_mipi_flush,
        .close = __tdd_disp_mipi_close,
    };

    TDD_DISP_DEV_INFO_T dev_info = {
        .type     = TUYA_DISPLAY_MIPI_DSI,
        .width    = mipi->cfg.width,
        .height   = mipi->cfg.height,
        .is_swap  = mipi->is_swap,
        .has_vram = mipi->has_vram,
        .fmt      = mipi->cfg.pixel_fmt,
        .rotation = mipi->rotation,
        .bl       = mipi->bl,
        .power    = mipi->power,
    };

    OPERATE_RET rt = tdl_disp_device_register(name, (TDD_DISP_DEV_HANDLE_T)dev, &intfs, &dev_info);
    if (rt != OPRT_OK) {
        tal_free(dev);
    }

    return rt;
}

#endif /* ENABLE_MIPI_DSI */
