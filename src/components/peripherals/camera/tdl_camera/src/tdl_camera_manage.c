/**
 * @file tdl_camera_manage.c
 * @brief Camera device management module
 *
 * This module provides camera device management functionality, including
 * device registration, frame buffer management, raw and encoded frame
 * processing, and callback handling. It supports multiple camera devices
 * with a bounded zero-wait message ring per stream, session generation
 * isolation and a retryable close state machine.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 *
 */

#include "tuya_cloud_types.h"
#include "tuya_list.h"
#include "tal_api.h"

#if defined(CONFIG_ENABLE_DVP) && (CONFIG_ENABLE_DVP==1)
#include "tkl_dvp.h"
#endif

#include "tkl_memory.h"

#include "tdl_camera_manage.h"
#include "tdl_camera_driver.h"

/* The platform exposes TKL_* names; the camera code uses the TAL_* names. */
#include "tkl_system.h"
#define TAL_ENTER_CRITICAL() TKL_ENTER_CRITICAL()
#define TAL_EXIT_CRITICAL()  TKL_EXIT_CRITICAL()

/***********************************************************
************************macro define************************
***********************************************************/
#define CAMERA_RAW_FRAME_BUFF_CNT           (2)
#define CAMERA_ENCODE_FRAME_BUFF_CNT        (CAMERA_RAW_FRAME_BUFF_CNT << 2)

#define CAMERA_RAW_PER_PIXEL_MAX_BYTE (2)
#define CAMERA_ENCODE_MIN_COMP_PCT          (20) // Unit: percentage

#if defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM==1)
#define TDL_CAMERA_FRAME_MALLOC    tal_psram_malloc
#define TDL_CAMERA_FRAME_FREE      tal_psram_free
#else
#define TDL_CAMERA_FRAME_MALLOC    tal_malloc
#define TDL_CAMERA_FRAME_FREE      tal_free
#endif

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef enum {
    TDL_CAM_ST_CLOSED = 0,
    TDL_CAM_ST_OPENING,
    TDL_CAM_ST_OPEN,
    TDL_CAM_ST_CLOSING,
    TDL_CAM_ST_CLOSE_FAILED,
} TDL_CAM_STATE_E;

typedef struct {
    struct tuya_list_head       node;
    TDL_CAM_STATE_E       state;
    bool                  close_in_progress;
    bool                  close_pending;
    uint32_t              session_gen;
    uint32_t              consumer_cb_inflight;
    SEM_HANDLE            close_wait_sem;
    char                        name[CAMERA_DEV_NAME_MAX_LEN + 1];
   
    TDL_CAMERA_DEV_INFO_T       info;
    TDL_CAMERA_GET_FRAME_CB     get_raw_frame_cb;
    TDL_CAMERA_GET_FRAME_CB     get_encoded_frame_cb;

    struct tuya_list_head       raw_frame_node_list;
    struct tuya_list_head       encoded_frame_node_list;
    /* The list cannot say: it is also empty when every node is out with the
     * driver. */
    bool                        raw_pool_inited;
    bool                        encoded_pool_inited;
    uint32_t raw_buf_len;
    uint32_t encoded_buf_len;

    TDD_CAMERA_DEV_HANDLE_T     tdd_hdl;
    TDD_CAMERA_INTFS_T          intfs;
} CAMERA_DEVICE_T;

typedef struct {
    struct tuya_list_head       node;
    uint32_t                    buf_len;
    TDD_CAMERA_FRAME_T          tdd_frame;
} CAMERA_FRAME_NODE_T;

typedef struct {
    TDD_CAMERA_FRAME_T         *tdd_frame;
    CAMERA_DEVICE_T            *dev;
    uint32_t            session_gen;
} CAMERA_MSG_T;

typedef struct {
    CAMERA_MSG_T *msgs;
    uint32_t      cap;
    uint32_t      head;
    uint32_t      tail;
    uint32_t      count;
    SEM_HANDLE    sem;
} CAMERA_MSG_RING_T;

typedef struct {
    CAMERA_MSG_RING_T raw_ring;
    CAMERA_MSG_RING_T encoded_ring;
    THREAD_HANDLE     raw_thrd;
    THREAD_HANDLE     encoded_thrd;
    THREAD_HANDLE     raw_thrd_id;
    THREAD_HANDLE     encoded_thrd_id;
} CAMERA_MANAGE_INFO_T;

/***********************************************************
***********************variable define**********************
***********************************************************/
static struct tuya_list_head sg_camera_list = LIST_HEAD_INIT(sg_camera_list);
static CAMERA_MANAGE_INFO_T sg_camera_manage;

/***********************************************************
***********************function define**********************
***********************************************************/
/**
 * @brief Find camera device by name
 * @param name Camera device name
 * @return Pointer to camera device structure, or NULL if not found
 */
static CAMERA_DEVICE_T *__find_camera_device(char *name)
{
    CAMERA_DEVICE_T *camera_dev = NULL;
    struct tuya_list_head *pos = NULL;
    struct tuya_list_head *tmp = NULL;

    if (NULL == name) {
        return NULL;
    }

    tuya_list_for_each_safe(pos, tmp, &sg_camera_list)
    {
        camera_dev = tuya_list_entry(pos, CAMERA_DEVICE_T, node);
        if (0 == strncmp(camera_dev->name, name, CAMERA_DEV_NAME_MAX_LEN)) {
            return camera_dev;
        }
    }

    return NULL;
}

/**
 * @brief Find camera device by TDD handle
 * @param tdd_hdl TDD camera device handle
 * @return Pointer to camera device structure, or NULL if not found
 */
static CAMERA_DEVICE_T *__find_camera_device_from_tdd(TDD_CAMERA_DEV_HANDLE_T tdd_hdl)
{
    CAMERA_DEVICE_T *camera_dev = NULL;
    struct tuya_list_head *pos = NULL;
    struct tuya_list_head *tmp = NULL;

    if (NULL == tdd_hdl) {
        return NULL;
    }

    tuya_list_for_each_safe(pos, tmp, &sg_camera_list)
    {
        camera_dev = tuya_list_entry(pos, CAMERA_DEVICE_T, node);
        if (camera_dev->tdd_hdl == tdd_hdl) {
            return camera_dev;
        }
    }

    return NULL;
}

/**
 * @brief Check if frame format is encoded
 * @param fmt Frame format enumeration
 * @return true if frame format is encoded (JPEG/H264), false otherwise
 */
static bool __is_camera_frame_encoded(TUYA_FRAME_FMT_E fmt)
{
    bool is_encoded = false;

    switch (fmt) {
	case TUYA_FRAME_FMT_YUV422:
	case TUYA_FRAME_FMT_YUV420:
#if defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)
    case TUYA_FRAME_FMT_YUYV:
    case TUYA_FRAME_FMT_UYVY:
    case TUYA_FRAME_FMT_NV12:
#endif
    case TUYA_FRAME_FMT_RGB565:
    case TUYA_FRAME_FMT_RGB888:
        is_encoded = false;
		break;
    case TUYA_FRAME_FMT_JPEG:
    case TUYA_FRAME_FMT_H264:
#if defined(ENABLE_MIPI_CSI) && (ENABLE_MIPI_CSI == 1)
    case TUYA_FRAME_FMT_H265:
#endif
		is_encoded = true;
		break;
	default:
		break;
	}

	return is_encoded;
}

/**
 * @brief Release every node of a frame node list
 * @param phead Pointer to list head
 * @return none
 */
static void __camera_frame_node_free(struct tuya_list_head *phead)
{
    CAMERA_FRAME_NODE_T   *frame_node = NULL;
    struct tuya_list_head *pos        = NULL;
    struct tuya_list_head *tmp        = NULL;

    if (NULL == phead) {
        return;
    }

    tuya_list_for_each_safe(pos, tmp, phead)
    {
        frame_node = tuya_list_entry(pos, CAMERA_FRAME_NODE_T, node);
        tuya_list_del(&frame_node->node);
        if (frame_node->tdd_frame.frame.data != NULL) {
            TDL_CAMERA_FRAME_FREE(frame_node->tdd_frame.frame.data);
        }
        FreeNode(frame_node);
    }
}

/**
 * @brief Initialize camera frame node list
 * @param phead Pointer to list head
 * @param node_num Number of frame nodes to create
 * @param buf_len Buffer length for each frame node
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid,
 *         OPRT_MALLOC_FAILED on memory allocation failure
 */
static OPERATE_RET __camera_frame_node_init(struct tuya_list_head *phead, uint32_t node_num, uint32_t buf_len)
{
    CAMERA_FRAME_NODE_T *frame_node = NULL;
    uint32_t i;

    if(NULL == phead || 0 == buf_len || 0 == node_num) {
        return OPRT_INVALID_PARM;
    }

    for (i = 0; i < node_num; i++) {
        NEW_LIST_NODE(CAMERA_FRAME_NODE_T, frame_node);
        if (NULL == frame_node) {
            __camera_frame_node_free(phead);
            return OPRT_MALLOC_FAILED;
        }
        memset(frame_node, 0, sizeof(CAMERA_FRAME_NODE_T));

        frame_node->buf_len = buf_len;

        frame_node->tdd_frame.frame.data = TDL_CAMERA_FRAME_MALLOC(buf_len);
        if (NULL == frame_node->tdd_frame.frame.data) {
            FreeNode(frame_node);
            __camera_frame_node_free(phead);
            return OPRT_MALLOC_FAILED;
        }
        frame_node->tdd_frame.frame.data_len = buf_len;
        frame_node->tdd_frame.sys_param = (void *)frame_node;

        tuya_list_add(&frame_node->node, phead);
    }

    return OPRT_OK;
}

/**
 * @brief Initialize one bounded message ring and its counting semaphore
 * @param ring Pointer to the ring
 * @param cap Ring capacity in messages
 * @return OPRT_OK on success, error code otherwise
 */
static OPERATE_RET __camera_msg_ring_init(CAMERA_MSG_RING_T *ring, uint32_t cap)
{
    OPERATE_RET   rt   = OPRT_OK;
    CAMERA_MSG_T *msgs = NULL;
    SEM_HANDLE    sem  = NULL;

    if (NULL == ring || 0 == cap) {
        return OPRT_INVALID_PARM;
    }
    if (ring->msgs != NULL && ring->sem != NULL && ring->cap != 0) {
        return OPRT_OK;
    }

    msgs = (CAMERA_MSG_T *)tal_malloc(cap * sizeof(CAMERA_MSG_T));
    if (NULL == msgs) {
        return OPRT_MALLOC_FAILED;
    }
    memset(msgs, 0, cap * sizeof(CAMERA_MSG_T));

    rt = tal_semaphore_create_init(&sem, 0, cap);
    if (rt != OPRT_OK) {
        tal_free(msgs);
        return rt;
    }

    TAL_ENTER_CRITICAL();
    ring->msgs  = msgs;
    ring->sem   = sem;
    ring->cap   = cap;
    ring->head  = 0;
    ring->tail  = 0;
    ring->count = 0;
    TAL_EXIT_CRITICAL();

    return OPRT_OK;
}

/**
 * @brief Release one message ring and its semaphore
 * @param ring Pointer to the ring
 * @return none
 */
static void __camera_msg_ring_release(CAMERA_MSG_RING_T *ring)
{
    if (NULL == ring) {
        return;
    }
    if (ring->sem != NULL) {
        tal_semaphore_release(ring->sem);
        ring->sem = NULL;
    }
    if (ring->msgs != NULL) {
        tal_free(ring->msgs);
        ring->msgs = NULL;
    }
    ring->cap   = 0;
    ring->head  = 0;
    ring->tail  = 0;
    ring->count = 0;
}

/**
 * @brief Pop one message from the ring in a critical section
 * @param ring Pointer to the ring
 * @param msg Destination message
 * @return true when a message was popped
 */
static bool __camera_msg_ring_pop(CAMERA_MSG_RING_T *ring, CAMERA_MSG_T *msg)
	{
    bool got = false;

    TAL_ENTER_CRITICAL();
    if (ring->count > 0) {
        *msg        = ring->msgs[ring->head];
        ring->head  = (ring->head + 1U) % ring->cap;
        ring->count = ring->count - 1U;
        got         = true;
        }
    TAL_EXIT_CRITICAL();

    return got;
        }

/**
 * @brief Deliver one queued frame to the registered consumer callback
 * @param msg Message popped from the ring
 * @param encoded true for the encoded stream
 * @return none
 */
static void __camera_deliver_msg(CAMERA_MSG_T *msg, bool encoded)
{
    CAMERA_DEVICE_T         *dev = msg->dev;
    TDL_CAMERA_GET_FRAME_CB  cb  = NULL;
    bool                     deliver = false;
    bool                     wake    = false;

    if (NULL == dev || NULL == msg->tdd_frame) {
        return;
	}

    {
        TAL_ENTER_CRITICAL();
        if (dev->state == TDL_CAM_ST_OPEN && msg->session_gen == dev->session_gen) {
            cb = encoded ? dev->get_encoded_frame_cb : dev->get_raw_frame_cb;
            if (cb != NULL) {
                dev->consumer_cb_inflight++;
                deliver = true;
            }
        }
        TAL_EXIT_CRITICAL();
    }

    if (deliver) {
        cb((TDL_CAMERA_HANDLE_T)dev, &msg->tdd_frame->frame);

        {
            TAL_ENTER_CRITICAL();
            if (dev->consumer_cb_inflight > 0) {
                dev->consumer_cb_inflight--;
            }
            wake = (dev->state == TDL_CAM_ST_CLOSING && dev->consumer_cb_inflight == 0);
            TAL_EXIT_CRITICAL();
        }

        if (wake && dev->close_wait_sem != NULL) {
            tal_semaphore_post(dev->close_wait_sem);
        }
    }

    tdl_camera_release_tdd_frame(dev->tdd_hdl, msg->tdd_frame);
}

/**
 * @brief Shared consumer loop: wait for a wake, drain the ring, repeat
 * @param ring Pointer to the message ring
 * @param encoded true for the encoded stream
 * @return none
 */
static void __camera_flow_loop(CAMERA_MSG_RING_T *ring, bool encoded)
{
    CAMERA_MSG_T msg;

    while (1) {
        if (tal_semaphore_wait(ring->sem, SEM_WAIT_FOREVER) != OPRT_OK) {
            continue;
        }
        while (__camera_msg_ring_pop(ring, &msg)) {
            __camera_deliver_msg(&msg, encoded);
        }
    }
        }

/**
 * @brief Raw frame processing task
 * @param args Task arguments (unused)
 * @return none
 */
static void __raw_flow_task(void *args)
{
    (void)args;
    (void)tal_thread_get_id(&sg_camera_manage.raw_thrd_id);
    __camera_flow_loop(&sg_camera_manage.raw_ring, false);
	}

/**
 * @brief Encoded frame processing task
 * @param args Task arguments (unused)
 * @return none
 */
static void __encoded_flow_task(void *args)
{
    (void)args;
    (void)tal_thread_get_id(&sg_camera_manage.encoded_thrd_id);
    __camera_flow_loop(&sg_camera_manage.encoded_ring, true);
}

/**
 * @brief Initialize camera management rings and processing threads
 * @param out_fmt Output format mask (raw and/or encoded)
 * @return OPRT_OK on success, error code otherwise
 */
static volatile bool sg_manage_init_busy = false;
static volatile bool sg_raw_path_ready   = false;
static volatile bool sg_enc_path_ready   = false;

static void __camera_manage_init_lock(void)
{
    for (;;) {
        bool acquired = false;

        TAL_ENTER_CRITICAL();
        if (!sg_manage_init_busy) {
            sg_manage_init_busy = true;
            acquired            = true;
        }
        TAL_EXIT_CRITICAL();

        if (acquired) {
            return;
        }
        tal_system_sleep(1);
    }
}

static void __camera_manage_init_unlock(void)
{
    TAL_ENTER_CRITICAL();
    sg_manage_init_busy = false;
    TAL_EXIT_CRITICAL();
}

static OPERATE_RET __camera_manage_init(TDL_CAMERA_FMT_E out_fmt)
{
    OPERATE_RET rt = OPRT_OK;

    __camera_manage_init_lock();

    if ((out_fmt & TDL_IMG_FMT_RAW_MASK) && !sg_raw_path_ready) {
        rt = __camera_msg_ring_init(&sg_camera_manage.raw_ring, CAMERA_RAW_FRAME_BUFF_CNT);
        if (rt != OPRT_OK) {
            goto __EXIT;
        }
    
        if(NULL == sg_camera_manage.raw_thrd) {
            THREAD_CFG_T thread_cfg = {8192, THREAD_PRIO_1, "raw_flow_task"};
            rt = tal_thread_create_and_start(&(sg_camera_manage.raw_thrd), NULL, NULL, __raw_flow_task, NULL,
                                             &thread_cfg);
            if (rt != OPRT_OK) {
                __camera_msg_ring_release(&sg_camera_manage.raw_ring);
                goto __EXIT;
            }
        }
        sg_raw_path_ready = true;
    }

    if ((out_fmt & TDL_IMG_FMT_ENCODED_MASK) && !sg_enc_path_ready) {
        rt = __camera_msg_ring_init(&sg_camera_manage.encoded_ring, CAMERA_ENCODE_FRAME_BUFF_CNT);
        if (rt != OPRT_OK) {
            goto __EXIT;
        }
    
        if(NULL == sg_camera_manage.encoded_thrd) {
            THREAD_CFG_T thread_cfg = {8192, THREAD_PRIO_1, "encoded_flow_task"};
            rt = tal_thread_create_and_start(&(sg_camera_manage.encoded_thrd), NULL, NULL, __encoded_flow_task,
                                             NULL, &thread_cfg);
            if (rt != OPRT_OK) {
                __camera_msg_ring_release(&sg_camera_manage.encoded_ring);
                goto __EXIT;
        }
    }
        sg_enc_path_ready = true;
    }

__EXIT:
    __camera_manage_init_unlock();
    return rt;
}

/**
 * @brief Set a device lifecycle state under the critical section
 * @param camera_dev Camera device
 * @param state New state
 * @return none
 */
static void __camera_set_state(CAMERA_DEVICE_T *camera_dev, TDL_CAM_STATE_E state)
{
    TAL_ENTER_CRITICAL();
    camera_dev->state = state;
    TAL_EXIT_CRITICAL();
}

/**
 * @brief Compute the raw pool per-frame capacity for a request
 * @param camera_dev Camera device
 * @param cfg Requested configuration
 * @return Capacity in bytes, 0 when the geometry overflows uint32
 */
static uint32_t __camera_raw_pool_bytes(CAMERA_DEVICE_T *camera_dev, TDL_CAMERA_CFG_T *cfg)
{
    uint32_t max_w;
    uint32_t max_h;
    uint64_t bytes;

    if (camera_dev->info.raw_max_frame_bytes != 0) {
        return camera_dev->info.raw_max_frame_bytes;
    }

    max_w = (camera_dev->info.max_width > cfg->width) ? camera_dev->info.max_width : cfg->width;
    max_h = (camera_dev->info.max_height > cfg->height) ? camera_dev->info.max_height : cfg->height;
    bytes = (uint64_t)max_w * (uint64_t)max_h * CAMERA_RAW_PER_PIXEL_MAX_BYTE;
    if (bytes > UINT32_MAX) {
        return 0;
    }

    return (uint32_t)bytes;
}

/**
 * @brief Detect whether close is being requested from this device's consumer callback
 * @param camera_dev Camera device
 * @return true when the calling thread is one of the flow tasks and a callback is in flight
 */
static bool __camera_close_from_consumer(CAMERA_DEVICE_T *camera_dev)
{
    THREAD_HANDLE self     = NULL;
    bool          conflict = false;

    (void)tal_thread_get_id(&self);

    TAL_ENTER_CRITICAL();
    conflict = (self != NULL) && (camera_dev->consumer_cb_inflight > 0) &&
               ((self == sg_camera_manage.raw_thrd_id) || (self == sg_camera_manage.encoded_thrd_id));
    TAL_EXIT_CRITICAL();

    return conflict;
}

/**
 * @brief Find camera device by name
 * @param name Camera device name
 * @return Camera handle if found, NULL otherwise
 */
TDL_CAMERA_HANDLE_T tdl_camera_find_dev(char *name)
{
    return (TDL_CAMERA_HANDLE_T)__find_camera_device(name);
}

/**
 * @brief Get camera device information
 * @param camera_hdl Camera handle
 * @param dev_info Pointer to store device information
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid
 */
OPERATE_RET tdl_camera_dev_get_info(TDL_CAMERA_HANDLE_T camera_hdl, TDL_CAMERA_DEV_INFO_T *dev_info)
{
    CAMERA_DEVICE_T *camera_dev = (CAMERA_DEVICE_T *)camera_hdl;

    if (NULL == camera_dev || NULL == dev_info) {
        return OPRT_INVALID_PARM;
    }

    memcpy(dev_info, &camera_dev->info, sizeof(TDL_CAMERA_DEV_INFO_T));

    return OPRT_OK;
}

/**
 * @brief Open camera device with specified configuration
 * @param camera_hdl Camera handle
 * @param cfg Pointer to camera configuration structure
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid,
 *         or other error codes on initialization failure
 */
OPERATE_RET tdl_camera_dev_open(TDL_CAMERA_HANDLE_T camera_hdl,  TDL_CAMERA_CFG_T *cfg)
{
    OPERATE_RET rt = OPRT_OK;
    CAMERA_DEVICE_T *camera_dev = NULL;
    uint32_t         raw_pool_bytes = 0;
    uint32_t         session_gen    = 0;

    if(NULL == camera_hdl || NULL == cfg) {
        return OPRT_INVALID_PARM;
    }

    camera_dev = (CAMERA_DEVICE_T *)camera_hdl;

    {
        TAL_ENTER_CRITICAL();
        if (camera_dev->state == TDL_CAM_ST_CLOSED && !camera_dev->close_pending) {
            camera_dev->session_gen++;
            if (camera_dev->session_gen == 0) {
                camera_dev->session_gen++;
            }
            session_gen                   = camera_dev->session_gen;
            camera_dev->state             = TDL_CAM_ST_OPENING;
            camera_dev->close_in_progress = false;
        }
        TAL_EXIT_CRITICAL();
    }

    if (session_gen == 0) {
        return OPRT_RESOURCE_NOT_READY;
    }

    rt = __camera_manage_init(cfg->out_fmt);
    if (rt != OPRT_OK) {
        __camera_set_state(camera_dev, TDL_CAM_ST_CLOSED);
        return rt;
    }

    raw_pool_bytes = __camera_raw_pool_bytes(camera_dev, cfg);
    if (raw_pool_bytes == 0) {
        __camera_set_state(camera_dev, TDL_CAM_ST_CLOSED);
        return OPRT_BUFFER_NOT_ENOUGH;
    }

    if(cfg->out_fmt & TDL_IMG_FMT_RAW_MASK) {
        uint64_t need_bytes = (uint64_t)cfg->width * (uint64_t)cfg->height * CAMERA_RAW_PER_PIXEL_MAX_BYTE;

        if (need_bytes > raw_pool_bytes ||
            (camera_dev->raw_pool_inited && need_bytes > camera_dev->raw_buf_len)) {
            __camera_set_state(camera_dev, TDL_CAM_ST_CLOSED);
            return OPRT_BUFFER_NOT_ENOUGH;
        }
        if(!camera_dev->raw_pool_inited) {
            rt = __camera_frame_node_init(&camera_dev->raw_frame_node_list, CAMERA_RAW_FRAME_BUFF_CNT,
                                          raw_pool_bytes);
            if (rt != OPRT_OK) {
                __camera_set_state(camera_dev, TDL_CAM_ST_CLOSED);
                return rt;
            }
            camera_dev->raw_buf_len     = raw_pool_bytes;
            camera_dev->raw_pool_inited = true;
        }
        camera_dev->get_raw_frame_cb = cfg->get_frame_cb;
    }

    if(cfg->out_fmt & TDL_IMG_FMT_ENCODED_MASK) {
        uint32_t encoded_pool_bytes = camera_dev->info.encoded_max_au_bytes;

        if (encoded_pool_bytes == 0) {
            encoded_pool_bytes = (raw_pool_bytes * CAMERA_ENCODE_MIN_COMP_PCT + 99U) / 100U;
        }
        if (encoded_pool_bytes == 0) {
            __camera_set_state(camera_dev, TDL_CAM_ST_CLOSED);
            return OPRT_BUFFER_NOT_ENOUGH;
        }
        if(!camera_dev->encoded_pool_inited) {
            rt = __camera_frame_node_init(&camera_dev->encoded_frame_node_list, CAMERA_ENCODE_FRAME_BUFF_CNT,
                                          encoded_pool_bytes);
            if (rt != OPRT_OK) {
                __camera_set_state(camera_dev, TDL_CAM_ST_CLOSED);
                return rt;
            }
            camera_dev->encoded_buf_len     = encoded_pool_bytes;
            camera_dev->encoded_pool_inited = true;
        }
        camera_dev->get_encoded_frame_cb = cfg->get_encoded_frame_cb;
    }  
    
    camera_dev->info.fps     = cfg->fps;
    camera_dev->info.width   = cfg->width;
    camera_dev->info.height  = cfg->height;
    camera_dev->info.out_fmt = cfg->out_fmt;

    if(camera_dev->intfs.open) {
        TDD_CAMERA_OPEN_CFG_T open_cfg;

        memset(&open_cfg, 0, sizeof(open_cfg));
        open_cfg.fps     = camera_dev->info.fps;
        open_cfg.width   = camera_dev->info.width;
        open_cfg.height  = camera_dev->info.height;
        open_cfg.out_fmt = camera_dev->info.out_fmt;
        open_cfg.session_gen = session_gen;

        memcpy(&open_cfg.encoded_quality, &cfg->encoded_quality, sizeof(TUYA_DVP_ENCODED_QUALITY));

        rt = camera_dev->intfs.open(camera_dev->tdd_hdl, &open_cfg);
        if (rt != OPRT_OK) {
            OPERATE_RET crt = OPRT_OK;

            if (camera_dev->intfs.close) {
                crt = camera_dev->intfs.close(camera_dev->tdd_hdl);
            }
            TAL_ENTER_CRITICAL();
            if (crt == OPRT_OK) {
                camera_dev->state         = TDL_CAM_ST_CLOSED;
                camera_dev->close_pending = false;
            } else {
                camera_dev->state         = TDL_CAM_ST_CLOSE_FAILED;
                camera_dev->close_pending = true;
            }
            TAL_EXIT_CRITICAL();
            return rt;
        }
    }

    {
        TAL_ENTER_CRITICAL();
        camera_dev->state         = TDL_CAM_ST_OPEN;
        camera_dev->close_pending = false;
        TAL_EXIT_CRITICAL();
    }

    return OPRT_OK;
}

/**
 * @brief Close camera device
 * @param camera_hdl Camera handle
 * @return OPRT_OK on success, OPRT_RESOURCE_NOT_READY when the device is
 *         opening, closing or called from its own consumer callback
 */
OPERATE_RET tdl_camera_dev_close(TDL_CAMERA_HANDLE_T camera_hdl)
{
    CAMERA_DEVICE_T *camera_dev = (CAMERA_DEVICE_T *)camera_hdl;
    OPERATE_RET      rt         = OPRT_OK;
    bool             proceed    = false;
    bool             was_closed = false;

    if (NULL == camera_dev) {
        return OPRT_INVALID_PARM;
    }
    if (__camera_close_from_consumer(camera_dev)) {
        return OPRT_RESOURCE_NOT_READY;
    }

    {
        TAL_ENTER_CRITICAL();
        if (camera_dev->state == TDL_CAM_ST_CLOSED && !camera_dev->close_pending) {
            was_closed = true;
        } else if ((camera_dev->state == TDL_CAM_ST_OPEN || camera_dev->state == TDL_CAM_ST_CLOSE_FAILED ||
                    (camera_dev->state == TDL_CAM_ST_CLOSED && camera_dev->close_pending)) &&
                   !camera_dev->close_in_progress) {
            camera_dev->close_in_progress = true;
            camera_dev->state             = TDL_CAM_ST_CLOSING;
            proceed                       = true;
        }
        TAL_EXIT_CRITICAL();
    }

    if (was_closed) {
        return OPRT_OK;
    }
    if (!proceed) {
        return OPRT_RESOURCE_NOT_READY;
    }

    while (1) {
        uint32_t inflight = 0;

        {
            TAL_ENTER_CRITICAL();
            inflight = camera_dev->consumer_cb_inflight;
            TAL_EXIT_CRITICAL();
        }

        if (inflight == 0) {
            break;
        }
        (void)tal_semaphore_wait(camera_dev->close_wait_sem, 100);
    }

    if (camera_dev->intfs.close) {
        rt = camera_dev->intfs.close(camera_dev->tdd_hdl);
    }

    {
        TAL_ENTER_CRITICAL();
        if (rt == OPRT_OK && camera_dev->consumer_cb_inflight == 0) {
            camera_dev->state         = TDL_CAM_ST_CLOSED;
            camera_dev->close_pending = false;
        } else {
            camera_dev->state = TDL_CAM_ST_CLOSE_FAILED;
            if (rt == OPRT_OK) {
                rt = OPRT_COM_ERROR;
            }
        }
        camera_dev->close_in_progress = false;
        TAL_EXIT_CRITICAL();
    }

    return rt;
}

/**
 * @brief Change the encoder target bitrate while the stream is running
 * @param camera_hdl Camera handle
 * @param kbps target bitrate in kbps
 * @return OPRT_OK when accepted, OPRT_RESOURCE_NOT_READY when the encoder is
 *         still applying a previous request, OPRT_NOT_SUPPORTED when the
 *         device has no such control, or another error code
 */
OPERATE_RET tdl_camera_dev_set_bitrate(TDL_CAMERA_HANDLE_T camera_hdl, uint32_t kbps)
{
    CAMERA_DEVICE_T *camera_dev = (CAMERA_DEVICE_T *)camera_hdl;
    TDD_CAMERA_INTFS_T intfs;
    TDD_CAMERA_DEV_HANDLE_T tdd_hdl = NULL;
    bool is_open = false;

    if (NULL == camera_dev || 0 == kbps) {
        return OPRT_INVALID_PARM;
    }

    TAL_ENTER_CRITICAL();
    is_open = (camera_dev->state == TDL_CAM_ST_OPEN);
    intfs   = camera_dev->intfs;
    tdd_hdl = camera_dev->tdd_hdl;
    TAL_EXIT_CRITICAL();

    if (!is_open) {
        return OPRT_COM_ERROR;
    }
    if (NULL == intfs.set_bitrate) {
        return OPRT_NOT_SUPPORTED;
    }

    return intfs.set_bitrate(tdd_hdl, kbps);
}

/**
 * @brief Request an IDR frame from the encoder
 * @param camera_hdl Camera handle
 * @return OPRT_OK when accepted, OPRT_RESOURCE_NOT_READY when not open,
 *         OPRT_NOT_SUPPORTED when the driver has no such control
 */
OPERATE_RET tdl_camera_dev_force_idr(TDL_CAMERA_HANDLE_T camera_hdl)
{
    CAMERA_DEVICE_T *camera_dev = (CAMERA_DEVICE_T *)camera_hdl;
    TDD_CAMERA_INTFS_T intfs;
    TDD_CAMERA_DEV_HANDLE_T tdd_hdl = NULL;
    bool is_open = false;

    if (NULL == camera_dev) {
        return OPRT_INVALID_PARM;
    }

    TAL_ENTER_CRITICAL();
    is_open = (camera_dev->state == TDL_CAM_ST_OPEN);
    intfs   = camera_dev->intfs;
    tdd_hdl = camera_dev->tdd_hdl;
    TAL_EXIT_CRITICAL();

    if (!is_open) {
        return OPRT_RESOURCE_NOT_READY;
    }
    if (NULL == intfs.force_idr) {
        return OPRT_NOT_SUPPORTED;
    }

    return intfs.force_idr(tdd_hdl);
}

/**
 * @brief Set the sensor mirror / flip state
 * @param camera_hdl Camera handle
 * @param hmirror Mirror horizontally
 * @param vflip Flip vertically
 * @return OPRT_OK when accepted, OPRT_RESOURCE_NOT_READY when not open,
 *         OPRT_NOT_SUPPORTED when the driver has no such control
 */
OPERATE_RET tdl_camera_dev_set_mirror_flip(TDL_CAMERA_HANDLE_T camera_hdl, bool hmirror, bool vflip)
{
    CAMERA_DEVICE_T *camera_dev = (CAMERA_DEVICE_T *)camera_hdl;
    TDD_CAMERA_INTFS_T intfs;
    TDD_CAMERA_DEV_HANDLE_T tdd_hdl = NULL;
    bool is_open = false;

    if (NULL == camera_dev) {
        return OPRT_INVALID_PARM;
    }

    TAL_ENTER_CRITICAL();
    is_open = (camera_dev->state == TDL_CAM_ST_OPEN);
    intfs   = camera_dev->intfs;
    tdd_hdl = camera_dev->tdd_hdl;
    TAL_EXIT_CRITICAL();

    if (!is_open) {
        return OPRT_RESOURCE_NOT_READY;
    }
    if (NULL == intfs.set_mirror_flip) {
        return OPRT_NOT_SUPPORTED;
    }

    return intfs.set_mirror_flip(tdd_hdl, hmirror, vflip);
}

/**
 * @brief Register a camera device
 * @param name Camera device name
 * @param tdd_hdl TDD camera device handle
 * @param intfs Pointer to camera interface functions structure
 * @param dev_info Pointer to camera device information structure
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid,
 *         OPRT_MALLOC_FAILED on memory allocation failure
 */
OPERATE_RET tdl_camera_device_register(char *name, TDD_CAMERA_DEV_HANDLE_T tdd_hdl, TDD_CAMERA_INTFS_T *intfs,
                                       TDD_CAMERA_DEV_INFO_T *dev_info)
{
    CAMERA_DEVICE_T *camera_dev = NULL;
    TDD_CAMERA_DEV_INFO_T info;
    OPERATE_RET          rt = OPRT_OK;

    if (NULL == name || NULL == tdd_hdl || NULL == intfs || NULL == dev_info) {
        return OPRT_INVALID_PARM;
    }

    info = *dev_info;
    if (info.supported_raw_fmts == 0 && info.supported_enc_fmts == 0 && info.supported_fmts != 0) {
        info.supported_raw_fmts = (TDL_CAMERA_FMT_E)((uint32_t)info.supported_fmts & TDL_IMG_FMT_RAW_MASK);
        info.supported_enc_fmts = (TDL_CAMERA_FMT_E)((uint32_t)info.supported_fmts & TDL_IMG_FMT_ENCODED_MASK);
        info.allow_dual_stream  = (info.supported_raw_fmts != 0 && info.supported_enc_fmts != 0);
    } else {
        info.supported_fmts =
            (TDL_CAMERA_FMT_E)((uint32_t)info.supported_raw_fmts | (uint32_t)info.supported_enc_fmts);
    }

    dev_info->supported_raw_fmts = info.supported_raw_fmts;
    dev_info->supported_enc_fmts = info.supported_enc_fmts;
    dev_info->supported_fmts     = info.supported_fmts;
    dev_info->allow_dual_stream  = info.allow_dual_stream;

    NEW_LIST_NODE(CAMERA_DEVICE_T, camera_dev);
    if (NULL == camera_dev) {
        return OPRT_MALLOC_FAILED;
    }
    memset(camera_dev, 0, sizeof(CAMERA_DEVICE_T));

    strncpy(camera_dev->name, name, CAMERA_DEV_NAME_MAX_LEN);

    rt = tal_semaphore_create_init(&camera_dev->close_wait_sem, 0, 1);
    if (rt != OPRT_OK) {
        FreeNode(camera_dev);
        return rt;
    }

    camera_dev->info.type                   = info.type;
    camera_dev->info.max_fps                = info.max_fps;
    camera_dev->info.max_width              = info.max_width;
    camera_dev->info.max_height             = info.max_height;
    camera_dev->info.supported_fmts         = info.supported_fmts;
    camera_dev->info.supported_raw_fmts     = info.supported_raw_fmts;
    camera_dev->info.supported_enc_fmts     = info.supported_enc_fmts;
    camera_dev->info.allow_dual_stream      = info.allow_dual_stream;
    camera_dev->info.raw_max_frame_bytes    = info.raw_max_frame_bytes;
    camera_dev->info.encoded_max_au_bytes   = info.encoded_max_au_bytes;
    camera_dev->info.yuv_order              = info.yuv_order;
    camera_dev->state                       = TDL_CAM_ST_CLOSED;

    INIT_LIST_HEAD(&(camera_dev->raw_frame_node_list));
    INIT_LIST_HEAD(&(camera_dev->encoded_frame_node_list));

    camera_dev->tdd_hdl = tdd_hdl;

    memcpy(&camera_dev->intfs, intfs, sizeof(TDD_CAMERA_INTFS_T));

    tuya_list_add(&camera_dev->node, &sg_camera_list);

    return OPRT_OK;
}

/**
 * @brief Create a TDD frame from frame node pool
 * @param tdd_hdl TDD camera device handle
 * @param fmt Frame format enumeration
 * @return Pointer to TDD frame structure, or NULL if no frame available or device not found
 */
TDD_CAMERA_FRAME_T *tdl_camera_create_tdd_frame(TDD_CAMERA_DEV_HANDLE_T tdd_hdl, TUYA_FRAME_FMT_E fmt)
{
    CAMERA_DEVICE_T *camera_dev = NULL;
    struct tuya_list_head *pframe_list = NULL;
    CAMERA_FRAME_NODE_T *pnode = NULL;
    TDD_CAMERA_FRAME_T    *frame       = NULL;

    camera_dev = __find_camera_device_from_tdd(tdd_hdl);
    if (NULL == camera_dev) {
        return NULL;
    }

    TAL_ENTER_CRITICAL();

    if (camera_dev->state != TDL_CAM_ST_OPENING && camera_dev->state != TDL_CAM_ST_OPEN) {
        TAL_EXIT_CRITICAL();
        return NULL;
    }

    pframe_list = (false == __is_camera_frame_encoded(fmt)) ? &camera_dev->raw_frame_node_list
                                                            : &camera_dev->encoded_frame_node_list;

    if (!tuya_list_empty(pframe_list)) {
        pnode = tuya_list_entry(pframe_list->next, CAMERA_FRAME_NODE_T, node);
    tuya_list_del(&pnode->node);

    pnode->tdd_frame.frame.fmt = fmt;
    /* Restore buffer capacity for driver-side size checks. */
    pnode->tdd_frame.frame.data_len = pnode->buf_len;
        pnode->tdd_frame.session_gen     = camera_dev->session_gen;
        frame                            = &pnode->tdd_frame;
    }

    TAL_EXIT_CRITICAL();

    return frame;
}

/**
 * @brief Release TDD frame back to frame node pool
 * @param tdd_hdl TDD camera device handle
 * @param frame Pointer to TDD frame structure to release
 * @return none
 */
void tdl_camera_release_tdd_frame(TDD_CAMERA_DEV_HANDLE_T tdd_hdl, TDD_CAMERA_FRAME_T *frame)
{    
    CAMERA_DEVICE_T *camera_dev = NULL;
    struct tuya_list_head *pframe_list = NULL;
    CAMERA_FRAME_NODE_T *pnode = NULL;

    if(NULL == frame || NULL == tdd_hdl) {
        return;
    }

    if(NULL == frame->sys_param) {
        PR_ERR("frame sys_param is NULL");
        return;
    }

    camera_dev = __find_camera_device_from_tdd(tdd_hdl);
    if (NULL == camera_dev) {
        return;
    }

    TAL_ENTER_CRITICAL();

    pframe_list = (false == __is_camera_frame_encoded(frame->frame.fmt)) ? &camera_dev->raw_frame_node_list
                                                                         : &camera_dev->encoded_frame_node_list;

    pnode = (CAMERA_FRAME_NODE_T *)frame->sys_param;

    tuya_list_add_tail(&pnode->node, pframe_list);

    frame->frame.id = 0;
    frame->frame.is_complete = 0;
    frame->frame.data_len = 0;
    frame->frame.width = 0;
    frame->frame.height = 0;
    frame->frame.total_frame_len = 0;

    TAL_EXIT_CRITICAL();
}

/**
 * @brief Try to post a TDD frame to the processing ring without waiting
 * @param tdd_hdl TDD camera device handle
 * @param frame Pointer to TDD frame structure to post
 * @return OPRT_OK on success, OPRT_EXCEED_UPPER_LIMIT when the ring is full
 *         (the caller keeps ownership), or another error code
 */
OPERATE_RET tdl_camera_try_post_tdd_frame(TDD_CAMERA_DEV_HANDLE_T tdd_hdl, TDD_CAMERA_FRAME_T *frame)
{
    CAMERA_DEVICE_T *camera_dev = NULL;
    CAMERA_MSG_RING_T *ring       = NULL;
    CAMERA_MSG_T      *slot       = NULL;

    if(NULL == frame || NULL == tdd_hdl) {
        return OPRT_INVALID_PARM;
    }
    if(NULL == frame->sys_param) {
        return OPRT_INVALID_PARM;
    }

    camera_dev = __find_camera_device_from_tdd(tdd_hdl);
    if (NULL == camera_dev) {
        return OPRT_COM_ERROR;
    }

    ring = (false == __is_camera_frame_encoded(frame->frame.fmt)) ? &sg_camera_manage.raw_ring
                                                                  : &sg_camera_manage.encoded_ring;
    if (NULL == ring->msgs || NULL == ring->sem) {
        return OPRT_RESOURCE_NOT_READY;
    }

    TAL_ENTER_CRITICAL();
    if (camera_dev->state != TDL_CAM_ST_OPEN) {
        TAL_EXIT_CRITICAL();
        return OPRT_RESOURCE_NOT_READY;
    }
    if (ring->count == ring->cap) {
        TAL_EXIT_CRITICAL();
        return OPRT_EXCEED_UPPER_LIMIT;
    }

    slot              = &ring->msgs[ring->tail];
    slot->tdd_frame   = frame;
    slot->dev         = camera_dev;
    slot->session_gen = frame->session_gen;
    ring->tail        = (ring->tail + 1U) % ring->cap;
    ring->count       = ring->count + 1U;
    TAL_EXIT_CRITICAL();

    tal_semaphore_post(ring->sem);

    return OPRT_OK;
}

/**
 * @brief Post TDD frame to processing queue
 * @param tdd_hdl TDD camera device handle
 * @param frame Pointer to TDD frame structure to post
 * @return OPRT_OK on success, OPRT_EXCEED_UPPER_LIMIT when the ring is full
 *         (the caller keeps ownership), or another error code
 */
OPERATE_RET tdl_camera_post_tdd_frame(TDD_CAMERA_DEV_HANDLE_T tdd_hdl, TDD_CAMERA_FRAME_T *frame)
{
    return tdl_camera_try_post_tdd_frame(tdd_hdl, frame);
}