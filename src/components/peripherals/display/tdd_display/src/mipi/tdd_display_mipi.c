/**
 * @file tdd_display_mipi.c
 * @brief TDD MIPI-DSI display bus driver built on top of standard tkl_mipi_dsi.
 *
 * Frame lifetime is covered by N credit slots. A slot stays occupied from the
 * moment flush() hands the frame to the controller until the release task has
 * returned the user's free_cb and cleared it, so busy/alias detection stays
 * valid for the whole life of a frame and never dereferences freed memory.
 * Completion notifications only move a slot to COMPLETED_PENDING_RELEASE and
 * push its index into a bounded ring; the user callback always runs in task
 * context, outside every lock and critical section.
 *
 * Lock order is fixed: bus_owner_lock -> dev_lock -> critical section. Waiting
 * barriers and user callbacks are never called with any of them held.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"

#if defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)

#include "tkl_gpio.h"
#include "tkl_mipi_dsi.h"
#include "tkl_system.h"
#include "tdd_display_mipi.h"

/***********************************************************
************************macro define************************
***********************************************************/
#define DISP_MIPI_FB_SLOTS_DEFAULT 4U
#define DISP_MIPI_FB_SLOTS_MAX     4U

#define TDD_MIPI_REL_TASK_STACK  3072U
#define TDD_MIPI_REL_TASK_PRIO   THREAD_PRIO_2
#define TDD_MIPI_REL_WAIT_MS     20U
#define TDD_MIPI_CLOSE_WAIT_MS   5000U
#define TDD_MIPI_BARRIER_STEP_MS 10U
#define TDD_MIPI_EXIT_WAIT_MS    1000U

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef enum {
    TDD_MIPI_SLOT_FREE = 0,
    TDD_MIPI_SLOT_SUBMITTED,
    TDD_MIPI_SLOT_COMPLETED_PENDING_RELEASE,
    TDD_MIPI_SLOT_RELEASING,
} TDD_MIPI_SLOT_STATE_E;

typedef enum {
    TDD_MIPI_STATE_CLOSED = 0,
    TDD_MIPI_STATE_OPENING,
    TDD_MIPI_STATE_OPEN,
    TDD_MIPI_STATE_STOPPING,
} TDD_MIPI_STATE_E;

typedef struct {
    TDL_DISP_FRAME_BUFF_T *owner;
    uint8_t               *buffer;
    FRAME_BUFF_FREE_CB     user_free_cb;
    TDD_MIPI_SLOT_STATE_E  state;
} TDD_MIPI_SLOT_T;

typedef struct {
    uint8_t idx[DISP_MIPI_FB_SLOTS_MAX];
    uint8_t head;
    uint8_t tail;
    uint8_t count;
} TDD_MIPI_DONE_RING_T;

typedef struct {
    TDD_DISP_MIPI_CFG_T      cfg;
    TUYA_DISPLAY_PIXEL_FMT_E fmt;
    MUTEX_HANDLE             dev_lock;
    TDD_MIPI_STATE_E         state;
    bool                     close_in_progress;
    uint8_t                  slot_num;
    TDD_MIPI_SLOT_T          slots[DISP_MIPI_FB_SLOTS_MAX];
    TDD_MIPI_DONE_RING_T     done_ring;
    uint32_t                 release_inflight;
    THREAD_HANDLE            rel_task;
    SEM_HANDLE               rel_sem;
    SEM_HANDLE               rel_exit_sem;
    SEM_HANDLE               close_wait_sem;
    volatile bool            rel_in_cb;
    volatile bool            rel_task_exit;
    bool                     workers_ready;
    bool                     reset_gpio_ready;
    bool                     power_gpio_ready;
} TDD_MIPI_DEV_T;

/***********************************************************
***********************variable define**********************
***********************************************************/
static MUTEX_HANDLE    sg_bus_owner_lock = NULL;
static TDD_MIPI_DEV_T *sg_active_owner   = NULL;

/***********************************************************
********************function declaration********************
***********************************************************/
static OPERATE_RET __tdd_mipi_check_cmds(const TDD_DISP_MIPI_INIT_CMD_T *cmds, uint16_t num);

/***********************************************************
***********************function define**********************
***********************************************************/
static TUYA_GPIO_LEVEL_E __tdd_mipi_idle_level(const TUYA_DISPLAY_IO_CTRL_T *io)
{
    return (io->active_level == TUYA_GPIO_LEVEL_HIGH) ? TUYA_GPIO_LEVEL_LOW : TUYA_GPIO_LEVEL_HIGH;
}

static OPERATE_RET __tdd_mipi_io_init(const TUYA_DISPLAY_IO_CTRL_T *io, TUYA_GPIO_LEVEL_E level)
{
    TUYA_GPIO_BASE_CFG_T gpio_cfg;

    if (io->pin >= TUYA_GPIO_NUM_MAX) {
        return OPRT_OK;
    }

    memset(&gpio_cfg, 0, sizeof(gpio_cfg));
    gpio_cfg.mode   = TUYA_GPIO_PUSH_PULL;
    gpio_cfg.direct = TUYA_GPIO_OUTPUT;
    gpio_cfg.level  = level;

    return tkl_gpio_init(io->pin, &gpio_cfg);
}

static void __tdd_mipi_io_write(const TUYA_DISPLAY_IO_CTRL_T *io, bool active)
{
    if (io->pin >= TUYA_GPIO_NUM_MAX) {
        return;
    }

    (void)tkl_gpio_write(io->pin, active ? io->active_level : __tdd_mipi_idle_level(io));
}

static void __tdd_mipi_io_deinit(const TUYA_DISPLAY_IO_CTRL_T *io)
{
    if (io->pin >= TUYA_GPIO_NUM_MAX) {
        return;
    }

    (void)tkl_gpio_deinit(io->pin);
}

static uint16_t __tdd_mipi_delay(const TDD_MIPI_DEV_T *dev, uint8_t stage)
{
    if (dev->cfg.reset_delay_ms[stage] != 0U) {
        return dev->cfg.reset_delay_ms[stage];
    }

    return 10U;
}

static OPERATE_RET __tdd_mipi_send_init_cmds(const TDD_MIPI_DEV_T *dev)
{
    OPERATE_RET rt;

    for (uint16_t i = 0; i < dev->cfg.init_cmds_num; i++) {
        const TDD_DISP_MIPI_INIT_CMD_T *cmd = &dev->cfg.init_cmds[i];

        if (cmd->cmd != 0U) {
            rt = tkl_mipi_dsi_tx_cmd(cmd->cmd, cmd->data, cmd->len);
            if (rt != OPRT_OK) {
                PR_ERR("panel init cmd 0x%02x failed: %d", cmd->cmd, rt);
                return rt;
            }
        }

        if (cmd->delay_ms != 0U) {
            tal_system_sleep(cmd->delay_ms);
        }
    }

    return OPRT_OK;
}

static void __tdd_mipi_reset_pulse(const TDD_MIPI_DEV_T *dev)
{
    __tdd_mipi_io_write(&dev->cfg.reset, false);
    tal_system_sleep(__tdd_mipi_delay(dev, 0));
    __tdd_mipi_io_write(&dev->cfg.reset, true);
    tal_system_sleep(__tdd_mipi_delay(dev, 1));
    __tdd_mipi_io_write(&dev->cfg.reset, false);
    tal_system_sleep(__tdd_mipi_delay(dev, 2));
}

static void __tdd_mipi_slot_clear(TDD_MIPI_DEV_T *dev, uint8_t idx)
{
    dev->slots[idx].owner        = NULL;
    dev->slots[idx].buffer       = NULL;
    dev->slots[idx].user_free_cb = NULL;
    dev->slots[idx].state        = TDD_MIPI_SLOT_FREE;
}

static void __tdd_mipi_tkl_done_cb(void *buffer)
{
    TDD_MIPI_DEV_T       *dev = sg_active_owner;
    TDD_MIPI_DONE_RING_T *ring;
    uint8_t              *buf = (uint8_t *)buffer;
    uint32_t              irq_mask;
    bool                  matched = false;

    if (dev == NULL || buf == NULL || dev->rel_sem == NULL) {
        return;
    }

    ring     = &dev->done_ring;
    irq_mask = tkl_system_enter_critical();
    for (uint8_t i = 0; i < dev->slot_num; i++) {
        if (dev->slots[i].state == TDD_MIPI_SLOT_SUBMITTED && dev->slots[i].buffer == buf) {
            dev->slots[i].state   = TDD_MIPI_SLOT_COMPLETED_PENDING_RELEASE;
            ring->idx[ring->tail] = i;
            ring->tail            = (uint8_t)((ring->tail + 1U) % dev->slot_num);
            ring->count++;
            matched = true;
            break;
        }
    }
    tkl_system_exit_critical(irq_mask);

    if (matched) {
        (void)tal_semaphore_post(dev->rel_sem);
    }
}

static bool __tdd_mipi_slot_pop(TDD_MIPI_DEV_T *dev, uint8_t *idx, TDL_DISP_FRAME_BUFF_T **owner,
                                FRAME_BUFF_FREE_CB *free_cb)
{
    TDD_MIPI_DONE_RING_T *ring = &dev->done_ring;
    uint32_t              irq_mask;
    uint8_t               slot;
    bool                  popped = false;

    irq_mask = tkl_system_enter_critical();
    if (ring->count > 0U) {
        slot       = ring->idx[ring->head];
        ring->head = (uint8_t)((ring->head + 1U) % dev->slot_num);
        ring->count--;
        if (dev->slots[slot].state == TDD_MIPI_SLOT_COMPLETED_PENDING_RELEASE) {
            dev->slots[slot].state = TDD_MIPI_SLOT_RELEASING;
            dev->release_inflight++;
            *idx     = slot;
            *owner   = dev->slots[slot].owner;
            *free_cb = dev->slots[slot].user_free_cb;
            popped   = true;
        }
    }
    tkl_system_exit_critical(irq_mask);

    return popped;
}

static bool __tdd_mipi_slot_retire(TDD_MIPI_DEV_T *dev, uint8_t idx)
{
    uint32_t irq_mask;
    bool     wake_close = false;

    irq_mask = tkl_system_enter_critical();
    __tdd_mipi_slot_clear(dev, idx);
    if (dev->release_inflight > 0U) {
        dev->release_inflight--;
    }
    if (dev->state == TDD_MIPI_STATE_STOPPING && dev->done_ring.count == 0U && dev->release_inflight == 0U) {
        wake_close = true;
    }
    tkl_system_exit_critical(irq_mask);

    return wake_close;
}

static void __tdd_mipi_rel_task(void *arg)
{
    TDD_MIPI_DEV_T        *dev = (TDD_MIPI_DEV_T *)arg;
    TDL_DISP_FRAME_BUFF_T *owner;
    FRAME_BUFF_FREE_CB     free_cb;
    uint8_t                idx;

    for (;;) {
        if (dev->rel_task_exit) {
            break;
        }

        (void)tal_semaphore_wait(dev->rel_sem, TDD_MIPI_REL_WAIT_MS);

        if (dev->rel_task_exit) {
            break;
        }

        while (__tdd_mipi_slot_pop(dev, &idx, &owner, &free_cb)) {
            if (free_cb != NULL) {
                dev->rel_in_cb = true;
                free_cb(owner);
                dev->rel_in_cb = false;
            }

            if (__tdd_mipi_slot_retire(dev, idx) && dev->close_wait_sem != NULL) {
                (void)tal_semaphore_post(dev->close_wait_sem);
            }
        }
    }

    if (dev->rel_exit_sem != NULL) {
        (void)tal_semaphore_post(dev->rel_exit_sem);
    }
}

static void __tdd_mipi_sem_free(SEM_HANDLE *sem)
{
    if (*sem != NULL) {
        (void)tal_semaphore_release(*sem);
        *sem = NULL;
    }
}

static OPERATE_RET __tdd_mipi_workers_start(TDD_MIPI_DEV_T *dev)
{
    THREAD_CFG_T cfg;
    OPERATE_RET  rt;

    if (dev->workers_ready) {
        return OPRT_OK;
    }

    rt = tal_semaphore_create_init(&dev->rel_sem, 0, DISP_MIPI_FB_SLOTS_MAX);
    if (rt != OPRT_OK) {
        return rt;
    }
    rt = tal_semaphore_create_init(&dev->rel_exit_sem, 0, 1);
    if (rt != OPRT_OK) {
        goto __ERR;
    }
    rt = tal_semaphore_create_init(&dev->close_wait_sem, 0, 1);
    if (rt != OPRT_OK) {
        goto __ERR;
    }

    dev->rel_task_exit = false;

    memset(&cfg, 0, sizeof(cfg));
    cfg.stackDepth = TDD_MIPI_REL_TASK_STACK;
    cfg.priority   = TDD_MIPI_REL_TASK_PRIO;
    cfg.thrdname   = "mipi_disp_rel";

    rt = tal_thread_create_and_start(&dev->rel_task, NULL, NULL, __tdd_mipi_rel_task, dev, &cfg);
    if (rt != OPRT_OK) {
        PR_ERR("mipi release task create failed: %d", rt);
        dev->rel_task = NULL;
        goto __ERR;
    }

    dev->workers_ready = true;

    return OPRT_OK;

__ERR:
    __tdd_mipi_sem_free(&dev->close_wait_sem);
    __tdd_mipi_sem_free(&dev->rel_exit_sem);
    __tdd_mipi_sem_free(&dev->rel_sem);
    return rt;
}

static void __tdd_mipi_workers_stop(TDD_MIPI_DEV_T *dev)
{
    if (false == dev->workers_ready) {
        return;
    }

    dev->rel_task_exit = true;
    if (dev->rel_sem != NULL) {
        (void)tal_semaphore_post(dev->rel_sem);
    }
    if (dev->rel_exit_sem != NULL) {
        (void)tal_semaphore_wait(dev->rel_exit_sem, TDD_MIPI_EXIT_WAIT_MS);
    }
    if (dev->rel_task != NULL) {
        (void)tal_thread_delete(dev->rel_task);
        dev->rel_task = NULL;
    }

    if (dev->close_wait_sem != NULL) {
        (void)tal_semaphore_release(dev->close_wait_sem);
        dev->close_wait_sem = NULL;
    }
    if (dev->rel_exit_sem != NULL) {
        (void)tal_semaphore_release(dev->rel_exit_sem);
        dev->rel_exit_sem = NULL;
    }
    if (dev->rel_sem != NULL) {
        (void)tal_semaphore_release(dev->rel_sem);
        dev->rel_sem = NULL;
    }

    dev->workers_ready = false;
}

static OPERATE_RET __tdd_mipi_wait_quiescent(TDD_MIPI_DEV_T *dev)
{
    uint32_t elapsed = 0;
    uint32_t irq_mask;
    bool     done;

    if (false == dev->workers_ready) {
        return OPRT_OK;
    }

    for (;;) {
        irq_mask = tkl_system_enter_critical();
        done     = (dev->done_ring.count == 0U && dev->release_inflight == 0U);
        tkl_system_exit_critical(irq_mask);

        if (done) {
            return OPRT_OK;
        }
        if (elapsed >= TDD_MIPI_CLOSE_WAIT_MS) {
            return OPRT_TIMEOUT;
        }

        if (dev->close_wait_sem != NULL) {
            (void)tal_semaphore_wait(dev->close_wait_sem, TDD_MIPI_BARRIER_STEP_MS);
        } else {
            tal_system_sleep(TDD_MIPI_BARRIER_STEP_MS);
        }
        elapsed += TDD_MIPI_BARRIER_STEP_MS;
    }
}

static void __tdd_mipi_slots_drain(TDD_MIPI_DEV_T *dev)
{
    TDL_DISP_FRAME_BUFF_T *owner;
    FRAME_BUFF_FREE_CB     free_cb;
    uint32_t               irq_mask;
    bool                   claimed;

    for (uint8_t i = 0; i < dev->slot_num; i++) {
        owner   = NULL;
        free_cb = NULL;
        claimed = false;

        irq_mask = tkl_system_enter_critical();
        if (dev->slots[i].state == TDD_MIPI_SLOT_SUBMITTED) {
            dev->slots[i].state = TDD_MIPI_SLOT_RELEASING;
            owner               = dev->slots[i].owner;
            free_cb             = dev->slots[i].user_free_cb;
            claimed             = true;
        }
        tkl_system_exit_critical(irq_mask);

        if (false == claimed) {
            continue;
        }

        if (free_cb != NULL) {
            free_cb(owner);
        }

        irq_mask = tkl_system_enter_critical();
        __tdd_mipi_slot_clear(dev, i);
        tkl_system_exit_critical(irq_mask);
    }
}

static void __tdd_mipi_power_down(TDD_MIPI_DEV_T *dev)
{
    if (dev->cfg.power_owned_by_tdd) {
        if (dev->reset_gpio_ready) {
            __tdd_mipi_io_write(&dev->cfg.reset, true);
        }
        if (dev->power_gpio_ready) {
            __tdd_mipi_io_write(&dev->cfg.power, false);
            __tdd_mipi_io_deinit(&dev->cfg.power);
            dev->power_gpio_ready = false;
        }
    } else if (dev->reset_gpio_ready) {
        __tdd_mipi_io_write(&dev->cfg.reset, false);
    }

    if (dev->reset_gpio_ready) {
        __tdd_mipi_io_deinit(&dev->cfg.reset);
        dev->reset_gpio_ready = false;
    }
}

static OPERATE_RET __tdd_mipi_strict_power_up(TDD_MIPI_DEV_T *dev, bool *dsi_up)
{
    OPERATE_RET rt;

    rt = __tdd_mipi_io_init(&dev->cfg.reset, dev->cfg.reset.active_level);
    if (rt != OPRT_OK) {
        PR_ERR("panel reset gpio init failed: %d", rt);
        return rt;
    }
    dev->reset_gpio_ready = true;

    rt = __tdd_mipi_io_init(&dev->cfg.power, __tdd_mipi_idle_level(&dev->cfg.power));
    if (rt != OPRT_OK) {
        PR_ERR("panel power gpio init failed: %d", rt);
        return rt;
    }
    dev->power_gpio_ready = true;

    __tdd_mipi_io_write(&dev->cfg.power, true);
    tal_system_sleep(__tdd_mipi_delay(dev, 0));

    rt = tkl_mipi_dsi_set_input_mode((BOOL_T)(dev->cfg.input_decompress ? TRUE : FALSE));
    if (rt != OPRT_OK && (rt != OPRT_NOT_SUPPORTED || dev->cfg.input_decompress)) {
        PR_ERR("tkl_mipi_dsi_set_input_mode failed: %d", rt);
        return rt;
    }

    rt = tkl_mipi_dsi_init(&dev->cfg.cfg);
    if (rt != OPRT_OK) {
        PR_ERR("tkl_mipi_dsi_init failed: %d", rt);
        return rt;
    }
    *dsi_up = true;

    tal_system_sleep(__tdd_mipi_delay(dev, 1));
    __tdd_mipi_io_write(&dev->cfg.reset, false);
    tal_system_sleep(__tdd_mipi_delay(dev, 2));

    return OPRT_OK;
}

static OPERATE_RET __tdd_mipi_bus_up(TDD_MIPI_DEV_T *dev, bool *dsi_up)
{
    OPERATE_RET rt;

    rt = __tdd_mipi_io_init(&dev->cfg.reset, __tdd_mipi_idle_level(&dev->cfg.reset));
    if (rt != OPRT_OK) {
        PR_ERR("panel reset gpio init failed: %d", rt);
        return rt;
    }
    dev->reset_gpio_ready = true;

    rt = tkl_mipi_dsi_set_input_mode((BOOL_T)(dev->cfg.input_decompress ? TRUE : FALSE));
    if (rt != OPRT_OK && (rt != OPRT_NOT_SUPPORTED || dev->cfg.input_decompress)) {
        PR_ERR("tkl_mipi_dsi_set_input_mode failed: %d", rt);
        return rt;
    }

    rt = tkl_mipi_dsi_init(&dev->cfg.cfg);
    if (rt != OPRT_OK) {
        PR_ERR("tkl_mipi_dsi_init failed: %d", rt);
        return rt;
    }
    *dsi_up = true;

    __tdd_mipi_reset_pulse(dev);

    return OPRT_OK;
}

static void __tdd_mipi_release_owner(TDD_MIPI_DEV_T *dev)
{
    tal_mutex_lock(sg_bus_owner_lock);
    if (sg_active_owner == dev) {
        sg_active_owner = NULL;
    }
    tal_mutex_unlock(sg_bus_owner_lock);
}

static void __tdd_mipi_teardown(TDD_MIPI_DEV_T *dev)
{
    (void)__tdd_mipi_wait_quiescent(dev);
    __tdd_mipi_slots_drain(dev);
    __tdd_mipi_workers_stop(dev);
    __tdd_mipi_power_down(dev);
}

static OPERATE_RET __tdd_disp_mipi_open(TDD_DISP_DEV_HANDLE_T device)
{
    TDD_MIPI_DEV_T *dev = (TDD_MIPI_DEV_T *)device;
    OPERATE_RET     rt;
    bool            dsi_up = false;

    if (dev == NULL || dev->dev_lock == NULL) {
        return OPRT_INVALID_PARM;
    }

    tal_mutex_lock(sg_bus_owner_lock);
    tal_mutex_lock(dev->dev_lock);

    if (dev->state == TDD_MIPI_STATE_OPEN) {
        tal_mutex_unlock(dev->dev_lock);
        tal_mutex_unlock(sg_bus_owner_lock);
        return OPRT_OK;
    }

    if (dev->state != TDD_MIPI_STATE_CLOSED || (sg_active_owner != NULL && sg_active_owner != dev)) {
        tal_mutex_unlock(dev->dev_lock);
        tal_mutex_unlock(sg_bus_owner_lock);
        PR_ERR("mipi dsi controller is not available");
        return OPRT_RESOURCE_NOT_READY;
    }

    dev->state      = TDD_MIPI_STATE_OPENING;
    sg_active_owner = dev;

    tal_mutex_unlock(dev->dev_lock);
    tal_mutex_unlock(sg_bus_owner_lock);

    rt = __tdd_mipi_workers_start(dev);
    if (rt != OPRT_OK) {
        goto __EXIT;
    }

    if (dev->cfg.power_owned_by_tdd) {
        rt = __tdd_mipi_strict_power_up(dev, &dsi_up);
    } else {
        rt = __tdd_mipi_bus_up(dev, &dsi_up);
    }
    if (rt != OPRT_OK) {
        goto __ERR;
    }

    rt = __tdd_mipi_send_init_cmds(dev);
    if (rt != OPRT_OK) {
        goto __ERR;
    }

    tal_mutex_lock(dev->dev_lock);
    dev->state = TDD_MIPI_STATE_OPEN;
    tal_mutex_unlock(dev->dev_lock);

    PR_NOTICE("mipi panel up: %ux%u, %u lanes", (unsigned int)dev->cfg.cfg.width, (unsigned int)dev->cfg.cfg.height,
              (unsigned int)dev->cfg.cfg.n_lanes);

    return OPRT_OK;

__ERR:
    if (dsi_up) {
        OPERATE_RET drt = tkl_mipi_dsi_deinit();
        if (drt != OPRT_OK) {
            PR_ERR("dsi deinit during rollback failed: %d", drt);
        }
    }
    __tdd_mipi_teardown(dev);

__EXIT:
    __tdd_mipi_release_owner(dev);

    tal_mutex_lock(dev->dev_lock);
    dev->state = TDD_MIPI_STATE_CLOSED;
    tal_mutex_unlock(dev->dev_lock);

    return rt;
}

static uint8_t __tdd_mipi_fmt_bpp(TUYA_DISPLAY_PIXEL_FMT_E fmt)
{
    switch (fmt) {
    case TUYA_PIXEL_FMT_RGB565:
    case TUYA_PIXEL_FMT_RGB565_LE:
        return 2U;
    case TUYA_PIXEL_FMT_RGB888:
        return 3U;
    case TUYA_PIXEL_FMT_ARGB8888:
        return 4U;
    default:
        return 0U;
    }
}

static OPERATE_RET __tdd_mipi_frame_check(const TDD_MIPI_DEV_T *dev, const TDL_DISP_FRAME_BUFF_T *frame)
{
    uint8_t  bpp;
    uint64_t need;

    if (dev->cfg.input_decompress) {
        return (frame->len > 0U) ? OPRT_OK : OPRT_NOT_SUPPORTED;
    }

    if (frame->fmt != dev->fmt || frame->width != dev->cfg.cfg.width || frame->height != dev->cfg.cfg.height) {
        return OPRT_NOT_SUPPORTED;
    }

    bpp = __tdd_mipi_fmt_bpp(dev->fmt);
    if (bpp == 0U) {
        return OPRT_NOT_SUPPORTED;
    }

    need = (uint64_t)frame->width * (uint64_t)frame->height * (uint64_t)bpp;
    if ((uint64_t)frame->len < need) {
        return OPRT_NOT_SUPPORTED;
    }

    return OPRT_OK;
}

static OPERATE_RET __tdd_mipi_slot_claim(TDD_MIPI_DEV_T *dev, TDL_DISP_FRAME_BUFF_T *frame, uint8_t *idx)
{
    uint32_t    irq_mask;
    uint8_t     free_idx = DISP_MIPI_FB_SLOTS_MAX;
    OPERATE_RET rt       = OPRT_EXCEED_UPPER_LIMIT;

    irq_mask = tkl_system_enter_critical();
    for (uint8_t i = 0; i < dev->slot_num; i++) {
        if (dev->slots[i].state == TDD_MIPI_SLOT_FREE) {
            if (free_idx == DISP_MIPI_FB_SLOTS_MAX) {
                free_idx = i;
            }
            continue;
        }
        if (dev->slots[i].owner == frame || dev->slots[i].buffer == frame->frame) {
            rt       = OPRT_COM_ERROR;
            free_idx = DISP_MIPI_FB_SLOTS_MAX;
            break;
        }
    }

    if (rt != OPRT_COM_ERROR && free_idx != DISP_MIPI_FB_SLOTS_MAX) {
        dev->slots[free_idx].owner        = frame;
        dev->slots[free_idx].buffer       = frame->frame;
        dev->slots[free_idx].user_free_cb = frame->free_cb;
        dev->slots[free_idx].state        = TDD_MIPI_SLOT_SUBMITTED;
        *idx                              = free_idx;
        rt                                = OPRT_OK;
    }

    tkl_system_exit_critical(irq_mask);

    return rt;
}

static OPERATE_RET __tdd_mipi_borrowed_check(TDD_MIPI_DEV_T *dev, const TDL_DISP_FRAME_BUFF_T *frame)
{
    uint32_t    irq_mask;
    OPERATE_RET rt = OPRT_OK;

    irq_mask = tkl_system_enter_critical();
    for (uint8_t i = 0; i < dev->slot_num; i++) {
        if (dev->slots[i].state == TDD_MIPI_SLOT_FREE) {
            continue;
        }
        if (dev->slots[i].owner == frame || dev->slots[i].buffer == frame->frame) {
            rt = OPRT_COM_ERROR;
            break;
        }
    }
    tkl_system_exit_critical(irq_mask);

    return rt;
}

static OPERATE_RET __tdd_disp_mipi_flush(TDD_DISP_DEV_HANDLE_T device, TDL_DISP_FRAME_BUFF_T *frame_buff)
{
    TDD_MIPI_DEV_T            *dev = (TDD_MIPI_DEV_T *)device;
    tkl_mipi_dsi_flush_frame_t tkl_frame;
    OPERATE_RET                rt;
    uint8_t                    idx       = 0;
    bool                       has_slot  = false;
    uint32_t                   irq_mask;

    if (dev == NULL || dev->dev_lock == NULL || frame_buff == NULL || frame_buff->frame == NULL) {
        return OPRT_INVALID_PARM;
    }

    tal_mutex_lock(dev->dev_lock);

    if (dev->state != TDD_MIPI_STATE_OPEN) {
        tal_mutex_unlock(dev->dev_lock);
        return OPRT_RESOURCE_NOT_READY;
    }

    rt = __tdd_mipi_frame_check(dev, frame_buff);
    if (rt != OPRT_OK) {
        tal_mutex_unlock(dev->dev_lock);
        return rt;
    }

    if (frame_buff->free_cb != NULL) {
        rt = __tdd_mipi_slot_claim(dev, frame_buff, &idx);
        if (rt != OPRT_OK) {
            tal_mutex_unlock(dev->dev_lock);
            return rt;
        }
        has_slot = true;
    } else {
        rt = __tdd_mipi_borrowed_check(dev, frame_buff);
        if (rt != OPRT_OK) {
            tal_mutex_unlock(dev->dev_lock);
            return rt;
        }
    }

    memset(&tkl_frame, 0, sizeof(tkl_frame));
    tkl_frame.buffer  = frame_buff->frame;
    tkl_frame.free_cb = has_slot ? __tdd_mipi_tkl_done_cb : NULL;

    rt = tkl_mipi_dsi_flush(&tkl_frame);
    if (rt == OPRT_INVALID_PARM || rt == OPRT_RESOURCE_NOT_READY) {
        if (has_slot) {
            irq_mask = tkl_system_enter_critical();
            __tdd_mipi_slot_clear(dev, idx);
            tkl_system_exit_critical(irq_mask);
        }
    } else if (rt != OPRT_OK) {
        rt = OPRT_COM_ERROR;
    }

    tal_mutex_unlock(dev->dev_lock);

    return rt;
}

static OPERATE_RET __tdd_disp_mipi_close(TDD_DISP_DEV_HANDLE_T device)
{
    TDD_MIPI_DEV_T *dev = (TDD_MIPI_DEV_T *)device;
    OPERATE_RET     rt;

    if (dev == NULL || dev->dev_lock == NULL) {
        return OPRT_INVALID_PARM;
    }

    /* Self-close guard: rel_in_cb is raised around the user free_cb, so a
     * close() issued from that callback is refused before any state changes.
     * Thread identity is not used because this platform's tkl_thread_get_id
     * returns one shared handle for every task. */
    if (dev->rel_in_cb) {
        return OPRT_RESOURCE_NOT_READY;
    }

    tal_mutex_lock(dev->dev_lock);

    if (dev->close_in_progress) {
        tal_mutex_unlock(dev->dev_lock);
        return OPRT_RESOURCE_NOT_READY;
    }

    if (dev->state == TDD_MIPI_STATE_CLOSED) {
        tal_mutex_unlock(dev->dev_lock);
        return OPRT_OK;
    }

    if (dev->state == TDD_MIPI_STATE_OPENING) {
        tal_mutex_unlock(dev->dev_lock);
        return OPRT_RESOURCE_NOT_READY;
    }

    dev->close_in_progress = true;
    dev->state             = TDD_MIPI_STATE_STOPPING;

    tal_mutex_unlock(dev->dev_lock);

    rt = tkl_mipi_dsi_deinit();
    if (rt != OPRT_OK) {
        PR_ERR("dsi deinit failed, close is retryable: %d", rt);
        tal_mutex_lock(dev->dev_lock);
        dev->close_in_progress = false;
        tal_mutex_unlock(dev->dev_lock);
        return rt;
    }

    rt = __tdd_mipi_wait_quiescent(dev);
    if (rt != OPRT_OK) {
        PR_ERR("mipi release barrier timed out");
        tal_mutex_lock(dev->dev_lock);
        dev->close_in_progress = false;
        tal_mutex_unlock(dev->dev_lock);
        return rt;
    }

    __tdd_mipi_slots_drain(dev);
    __tdd_mipi_workers_stop(dev);
    __tdd_mipi_power_down(dev);
    __tdd_mipi_release_owner(dev);

    tal_mutex_lock(dev->dev_lock);
    dev->state             = TDD_MIPI_STATE_CLOSED;
    dev->close_in_progress = false;
    tal_mutex_unlock(dev->dev_lock);

    return OPRT_OK;
}

static OPERATE_RET __tdd_mipi_check_cmds(const TDD_DISP_MIPI_INIT_CMD_T *cmds, uint16_t num)
{
    if ((num > 0U) != (cmds != NULL)) {
        return OPRT_INVALID_PARM;
    }

    for (uint16_t i = 0; i < num; i++) {
        if (cmds[i].len > 0U && cmds[i].data == NULL) {
            return OPRT_INVALID_PARM;
        }
    }

    return OPRT_OK;
}

static OPERATE_RET __tdd_mipi_check_cfg(const TDD_DISP_MIPI_CFG_T *mipi)
{
    if (mipi->cfg.width == 0U || mipi->cfg.height == 0U || mipi->cfg.clk == 0U) {
        return OPRT_INVALID_PARM;
    }

    if (mipi->cfg.n_lanes < 1U || mipi->cfg.n_lanes > 4U) {
        return OPRT_INVALID_PARM;
    }

    return __tdd_mipi_check_cmds(mipi->init_cmds, mipi->init_cmds_num);
}

OPERATE_RET tdd_disp_mipi_panel_register(char *name, const TDD_DISP_MIPI_PANEL_T *panel,
                                         const TDD_DISP_MIPI_BOARD_IO_T *io,
                                         const TDD_DISP_MIPI_INIT_CMD_T *override_cmds, uint16_t override_cmds_num)
{
    TDD_DISP_MIPI_CFG_T cfg;
    uint64_t            h_total;
    uint64_t            v_total;
    uint64_t            pclk;
    OPERATE_RET         rt;

    if (name == NULL || panel == NULL || io == NULL) {
        return OPRT_INVALID_PARM;
    }

    if (panel->width == 0U || panel->height == 0U || panel->fps == 0U) {
        return OPRT_INVALID_PARM;
    }

    if (panel->lanes < 1U || panel->lanes > 4U) {
        return OPRT_INVALID_PARM;
    }

    if (panel->hsync_pulse_width > 255U || panel->vsync_pulse_width > 255U) {
        return OPRT_INVALID_PARM;
    }

    rt = __tdd_mipi_check_cmds(panel->init_cmds, panel->init_cmds_num);
    if (rt != OPRT_OK) {
        return rt;
    }

    rt = __tdd_mipi_check_cmds(override_cmds, override_cmds_num);
    if (rt != OPRT_OK) {
        return rt;
    }

    h_total = (uint64_t)panel->width + (uint64_t)panel->hsync_pulse_width + (uint64_t)panel->hsync_back_porch +
              (uint64_t)panel->hsync_front_porch;
    v_total = (uint64_t)panel->height + (uint64_t)panel->vsync_pulse_width + (uint64_t)panel->vsync_back_porch +
              (uint64_t)panel->vsync_front_porch;
    pclk = h_total * v_total * (uint64_t)panel->fps;

    if (pclk == 0U || pclk > (uint64_t)UINT32_MAX) {
        return OPRT_INVALID_PARM;
    }

    memset(&cfg, 0, sizeof(cfg));
    cfg.cfg.clk               = (uint32_t)pclk;
    cfg.cfg.n_lanes           = panel->lanes;
    cfg.cfg.width             = panel->width;
    cfg.cfg.height            = panel->height;
    cfg.cfg.pixel_fmt         = panel->pixel_fmt;
    cfg.cfg.hsync_pulse_width = (uint8_t)panel->hsync_pulse_width;
    cfg.cfg.hsync_back_porch  = panel->hsync_back_porch;
    cfg.cfg.hsync_front_porch = panel->hsync_front_porch;
    cfg.cfg.vsync_pulse_width = (uint8_t)panel->vsync_pulse_width;
    cfg.cfg.vsync_back_porch  = panel->vsync_back_porch;
    cfg.cfg.vsync_front_porch = panel->vsync_front_porch;

    cfg.reset              = io->reset;
    cfg.power              = io->power;
    cfg.bl                 = io->bl;
    cfg.rotation           = io->rotation;
    cfg.is_swap            = io->is_swap;
    cfg.input_decompress   = io->input_decompress;
    cfg.has_vram           = panel->has_vram;
    cfg.power_owned_by_tdd = io->power_owned_by_tdd;
    cfg.max_inflight       = io->max_inflight;

    if (override_cmds != NULL && override_cmds_num > 0U) {
        cfg.init_cmds     = override_cmds;
        cfg.init_cmds_num = override_cmds_num;
    } else {
        cfg.init_cmds     = panel->init_cmds;
        cfg.init_cmds_num = panel->init_cmds_num;
    }

    for (uint8_t i = 0; i < 3U; i++) {
        cfg.reset_delay_ms[i] = (io->reset_delay_ms[i] != 0U) ? io->reset_delay_ms[i] : panel->reset_delay_ms[i];
    }

    return tdd_disp_mipi_device_register(name, &cfg);
}

OPERATE_RET tdd_disp_mipi_device_register(char *name, const TDD_DISP_MIPI_CFG_T *mipi)
{
    TDD_MIPI_DEV_T     *dev;
    TDD_DISP_INTFS_T    intfs;
    TDD_DISP_DEV_INFO_T dev_info;
    OPERATE_RET         rt;

    if (name == NULL || mipi == NULL) {
        return OPRT_INVALID_PARM;
    }

    rt = __tdd_mipi_check_cfg(mipi);
    if (rt != OPRT_OK) {
        PR_ERR("invalid mipi display cfg");
        return rt;
    }

    if (__tdd_mipi_fmt_bpp(mipi->cfg.pixel_fmt) == 0U) {
        PR_ERR("unsupported pixel format: %d", mipi->cfg.pixel_fmt);
        return OPRT_NOT_SUPPORTED;
    }

    if (sg_bus_owner_lock == NULL) {
        TUYA_CALL_ERR_RETURN(tal_mutex_create_init(&sg_bus_owner_lock));
    }

    dev = (TDD_MIPI_DEV_T *)tal_malloc(sizeof(TDD_MIPI_DEV_T));
    if (dev == NULL) {
        return OPRT_MALLOC_FAILED;
    }
    memset(dev, 0, sizeof(*dev));

    dev->cfg   = *mipi;
    dev->fmt   = mipi->cfg.pixel_fmt;
    dev->state = TDD_MIPI_STATE_CLOSED;

    dev->slot_num = (mipi->max_inflight != 0U) ? mipi->max_inflight : DISP_MIPI_FB_SLOTS_DEFAULT;
    if (dev->slot_num > DISP_MIPI_FB_SLOTS_MAX) {
        dev->slot_num = DISP_MIPI_FB_SLOTS_MAX;
    }

    rt = tal_mutex_create_init(&dev->dev_lock);
    if (rt != OPRT_OK) {
        tal_free(dev);
        return rt;
    }

    memset(&intfs, 0, sizeof(intfs));
    intfs.open  = __tdd_disp_mipi_open;
    intfs.flush = __tdd_disp_mipi_flush;
    intfs.close = __tdd_disp_mipi_close;

    memset(&dev_info, 0, sizeof(dev_info));
    dev_info.type     = TUYA_DISPLAY_MIPI_DSI;
    dev_info.width    = mipi->cfg.width;
    dev_info.height   = mipi->cfg.height;
    dev_info.is_swap  = mipi->is_swap;
    dev_info.has_vram = mipi->has_vram;
    dev_info.fmt      = mipi->cfg.pixel_fmt;
    dev_info.rotation = mipi->rotation;
    dev_info.bl       = mipi->bl;
    dev_info.power    = mipi->power;
    if (mipi->power_owned_by_tdd) {
        dev_info.power.pin = TUYA_GPIO_NUM_MAX;
    }

    rt = tdl_disp_device_register(name, (TDD_DISP_DEV_HANDLE_T)dev, &intfs, &dev_info);
    if (rt != OPRT_OK) {
        (void)tal_mutex_release(dev->dev_lock);
        tal_free(dev);
    }

    return rt;
}

#endif /* ENABLE_MIPI_DSI */
