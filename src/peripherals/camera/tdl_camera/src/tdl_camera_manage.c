/**
 * @file tdl_camera_manage.c
 * @brief Camera device management module
 *
 * This module provides camera device management functionality, including
 * device registration, frame buffer management, raw and encoded frame
 * processing, and callback handling. It supports multiple camera devices
 * and manages frame queues with separate threads for raw and encoded frames.
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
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
#include "tdl_camera_frame_internal.h"
#if defined(ENABLE_CAMERA_PHOTO) && ENABLE_CAMERA_PHOTO == 1
#include "tal_image_jpeg_encode.h"
#endif

/***********************************************************
************************macro define************************
***********************************************************/
#ifndef CAMERA_RAW_FRAME_BUFF_CNT
#define CAMERA_RAW_FRAME_BUFF_CNT           (2)
#endif
#define CAMERA_ENCODE_FRAME_BUFF_CNT        (CAMERA_RAW_FRAME_BUFF_CNT << 2)

#define CAMERA_RAW_FALLBACK_BYTES_PER_PIXEL (3U)
#define CAMERA_ENCODE_MIN_COMP_PCT          (20) // Unit: percentage

#if (defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM == 1)) || (defined(ENABLE_PSRAM) && (ENABLE_PSRAM == 1))
#define TDL_CAMERA_FRAME_MALLOC tkl_system_psram_malloc
#define TDL_CAMERA_FRAME_FREE   tkl_system_psram_free
#else
#define TDL_CAMERA_FRAME_MALLOC    tal_malloc
#define TDL_CAMERA_FRAME_FREE      tal_free
#endif

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef struct {
    struct tuya_list_head       node;
    bool                        is_open;
    bool                        is_streaming;
    char                        name[CAMERA_DEV_NAME_MAX_LEN + 1];
    MUTEX_HANDLE                mutex;
   
    TDL_CAMERA_DEV_INFO_T       info;
    TDL_CAMERA_GET_FRAME_CB     get_raw_frame_cb;
    TDL_CAMERA_GET_FRAME_CB     get_encoded_frame_cb;
    TDL_CAMERA_GET_FRAME_HANDLE_CB get_frame_handle_cb;
    TDD_CAMERA_FRAME_T            *latest;
    volatile bool                  photo_busy;
    uint32_t                       raw_capacity;
    uint32_t                       session;

    struct tuya_list_head       raw_frame_node_list;
    struct tuya_list_head       encoded_frame_node_list;
    /* The list cannot say: it is also empty when every node is out with the
     * driver. */
    bool                        raw_pool_inited;
    bool                        encoded_pool_inited;

    TDD_CAMERA_DEV_HANDLE_T     tdd_hdl;
    TDD_CAMERA_INTFS_T          intfs;
} CAMERA_DEVICE_T;

typedef struct {
    struct tuya_list_head       node;
    uint32_t                    buf_len;
    uint32_t                    refs;
    void                       *alloc_ptr;
    TDD_CAMERA_FRAME_T          tdd_frame;
} CAMERA_FRAME_NODE_T;

typedef struct {
    QUEUE_HANDLE                raw_frame_queue;
    QUEUE_HANDLE                encoded_frame_queue;
    THREAD_HANDLE               raw_thrd;
    THREAD_HANDLE               encoded_thrd;
}CAMERA_MANAGE_INFO_T;

typedef struct {
    TDD_CAMERA_FRAME_T         *tdd_frame;
    CAMERA_DEVICE_T            *dev;
    uint32_t                    session;
} CAMERA_MSG_T;

/***********************************************************
***********************variable define**********************
***********************************************************/
static struct tuya_list_head sg_camera_list = LIST_HEAD_INIT(sg_camera_list);
static CAMERA_MANAGE_INFO_T sg_camera_manage;
static TDL_CAMERA_FRAME_MEM_OPS_T sg_camera_frame_mem_ops;

void tdl_camera_set_frame_mem_ops(const TDL_CAMERA_FRAME_MEM_OPS_T *ops)
{
    if (ops == NULL || ops->alloc == NULL || ops->free == NULL) {
        memset(&sg_camera_frame_mem_ops, 0, sizeof(sg_camera_frame_mem_ops));
    } else {
        sg_camera_frame_mem_ops = *ops;
    }
}

static void *__camera_frame_alloc(size_t size)
{
    if (sg_camera_frame_mem_ops.alloc != NULL) {
        return sg_camera_frame_mem_ops.alloc(size);
    }
    return TDL_CAMERA_FRAME_MALLOC(size);
}

static void *__camera_frame_alloc_aligned(size_t size, void **alloc_ptr)
{
    const size_t align = 32U;
    uintptr_t aligned;
    void *raw;

    if (alloc_ptr == NULL || size > (size_t)-1 - (2U * align - 1U)) {
        return NULL;
    }
    raw = __camera_frame_alloc(((size + align - 1U) & ~(align - 1U)) + align - 1U);
    if (raw == NULL) {
        return NULL;
    }
    aligned = ((uintptr_t)raw + align - 1U) & ~(uintptr_t)(align - 1U);
    *alloc_ptr = raw;
    return (void *)aligned;
}

static uint32_t __camera_raw_frame_size(const TDL_CAMERA_CFG_T *cfg)
{
    uint32_t pixels = (uint32_t)cfg->width * cfg->height;

    if ((cfg->out_fmt & TDL_CAMERA_FMT_YUV422) != 0U) {
        return pixels * 2U;
    }
    /* Conservative fallback for a future raw format without an explicit size rule. */
    return pixels * CAMERA_RAW_FALLBACK_BYTES_PER_PIXEL;
}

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

    tuya_list_for_each_safe(pos, tmp, &sg_camera_list){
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

    tuya_list_for_each_safe(pos, tmp, &sg_camera_list){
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

	switch (fmt)
	{
	case TUYA_FRAME_FMT_YUV422:
	case TUYA_FRAME_FMT_YUV420:
    case TUYA_FRAME_FMT_RGB565:
    case TUYA_FRAME_FMT_RGB888:
        is_encoded = false;
		break;
    case TUYA_FRAME_FMT_JPEG:
    case TUYA_FRAME_FMT_H264:
		is_encoded = true;
		break;
	default:
		break;
	}

	return is_encoded;
}

/**
 * @brief Initialize camera frame node list
 * @param phead Pointer to list head
 * @param node_num Number of frame nodes to create
 * @param buf_len Buffer length for each frame node
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid,
 *         OPRT_MALLOC_FAILED on memory allocation failure
 */
static OPERATE_RET __camera_frame_node_init(struct tuya_list_head *phead, uint32_t node_num,\
                                            uint32_t buf_len)
{
    CAMERA_FRAME_NODE_T *frame_node = NULL;
    uint32_t i;

    if(NULL == phead || 0 == buf_len || 0 == node_num) {
        return OPRT_INVALID_PARM;
    }

    for (i = 0; i < node_num; i++) {
        NEW_LIST_NODE(CAMERA_FRAME_NODE_T, frame_node);
        if (NULL == frame_node) {
            goto allocation_failed;
        }
        memset(frame_node, 0, sizeof(CAMERA_FRAME_NODE_T));

        frame_node->buf_len = buf_len;

        frame_node->tdd_frame.frame.data =
            __camera_frame_alloc_aligned(buf_len, &frame_node->alloc_ptr);
        if (NULL == frame_node->tdd_frame.frame.data) {
            FreeNode(frame_node);
            goto allocation_failed;
        }
        frame_node->tdd_frame.frame.data_len = buf_len;
        frame_node->tdd_frame.sys_param = (void *)frame_node;

        tuya_list_add(&frame_node->node, phead);
    }

    return OPRT_OK;

allocation_failed:
    while (!tuya_list_empty(phead)) {
        frame_node = tuya_list_entry(phead->next, CAMERA_FRAME_NODE_T, node);
        tuya_list_del(&frame_node->node);
        if (sg_camera_frame_mem_ops.free != NULL) {
            sg_camera_frame_mem_ops.free(frame_node->alloc_ptr);
        } else {
            TDL_CAMERA_FRAME_FREE(frame_node->alloc_ptr);
        }
        FreeNode(frame_node);
    }
    return OPRT_MALLOC_FAILED;
}

static struct tdl_camera_frame __camera_borrow(CAMERA_DEVICE_T *dev, TDD_CAMERA_FRAME_T *capture)
{
    struct tdl_camera_frame frame = {0};
    frame.data                    = capture->frame.data;
    frame.info.fmt                = capture->frame.fmt;
    frame.info.width              = capture->frame.width;
    frame.info.height             = capture->frame.height;
    frame.info.data_len           = capture->frame.data_len;
    frame.info.capacity           = ((CAMERA_FRAME_NODE_T *)capture->sys_param)->buf_len;
    frame.info.stride             = (uint32_t)capture->frame.width * 2U;
    frame.info.yuv_order          = dev->info.yuv_order;
    frame.info.sequence           = capture->frame.id;
    return frame;
}

/**
 * @brief Raw frame processing task
 * @brief Continuously processes raw frames from queue and calls registered callback
 * @param args Task arguments (unused)
 */
#if defined(ENABLE_CAMERA_PHOTO) && ENABLE_CAMERA_PHOTO == 1
static void __camera_publish_latest(CAMERA_DEVICE_T *dev, TDD_CAMERA_FRAME_T *frame)
{
    TDD_CAMERA_FRAME_T *old = NULL;
    tal_mutex_lock(dev->mutex);
    if (dev->is_open && dev->is_streaming) {
        ++((CAMERA_FRAME_NODE_T *)frame->sys_param)->refs;
        old         = dev->latest;
        dev->latest = frame;
    }
    tal_mutex_unlock(dev->mutex);
    if (old != NULL) {
        tdl_camera_release_tdd_frame(dev->tdd_hdl, old);
    }
}
#endif

static void __raw_flow_task(void *args)
{
    CAMERA_MSG_T msg;

	while (1)
	{

		tal_queue_fetch(sg_camera_manage.raw_frame_queue, &msg, SEM_WAIT_FOREVER);
		if(NULL == msg.dev || NULL == msg.tdd_frame) {
            continue;
        }

        if (msg.session != msg.dev->session) {
            tdl_camera_release_tdd_frame(msg.dev->tdd_hdl, msg.tdd_frame);
            continue;
        }
        if (msg.tdd_frame->frame.is_complete && msg.tdd_frame->frame.fmt == TUYA_FRAME_FMT_YUV422 &&
            msg.tdd_frame->frame.width == msg.dev->info.width && msg.tdd_frame->frame.height == msg.dev->info.height &&
            msg.tdd_frame->frame.data_len == (uint32_t)msg.dev->info.width * msg.dev->info.height * 2U &&
            msg.tdd_frame->frame.data_len <= ((CAMERA_FRAME_NODE_T *)msg.tdd_frame->sys_param)->buf_len) {
#if defined(ENABLE_CAMERA_PHOTO) && ENABLE_CAMERA_PHOTO == 1
            __camera_publish_latest(msg.dev, msg.tdd_frame);
#endif
            if (msg.dev->is_open && msg.dev->is_streaming && msg.dev->get_frame_handle_cb != NULL) {
                struct tdl_camera_frame borrowed = __camera_borrow(msg.dev, msg.tdd_frame);
                msg.dev->get_frame_handle_cb((TDL_CAMERA_HANDLE_T)msg.dev, &borrowed);
            }
        }
        if (msg.dev->is_open && msg.dev->is_streaming && msg.dev->get_raw_frame_cb != NULL) {
            msg.dev->get_raw_frame_cb((TDL_CAMERA_HANDLE_T)msg.dev, &msg.tdd_frame->frame);
        }

        tdl_camera_release_tdd_frame(msg.dev->tdd_hdl, msg.tdd_frame);
    }
}

/**
 * @brief Encoded frame processing task
 * @brief Continuously processes encoded frames from queue and calls registered callback
 * @param args Task arguments (unused)
 */
static void __encoded_flow_task(void *args)
{
    CAMERA_MSG_T msg;

	while (1)
	{
		tal_queue_fetch(sg_camera_manage.encoded_frame_queue, &msg, SEM_WAIT_FOREVER);
		if(NULL == msg.dev || NULL == msg.tdd_frame) {
            continue;
        }

		if (msg.dev->is_open && msg.dev->is_streaming && msg.dev->get_encoded_frame_cb) {
            msg.dev->get_encoded_frame_cb((TDL_CAMERA_HANDLE_T)msg.dev, &msg.tdd_frame->frame);
        }

		tdl_camera_release_tdd_frame(msg.dev->tdd_hdl, msg.tdd_frame);
	}
}

/**
 * @brief Initialize camera management system
 * @brief Creates frame queues and processing threads based on output format requirements
 * @param out_fmt Output format mask (raw and/or encoded)
 * @return OPRT_OK on success, error code otherwise
 */
static OPERATE_RET __camera_manage_init(TDL_CAMERA_FMT_E out_fmt)
{
    OPERATE_RET rt;

    if(out_fmt & TDL_IMG_FMT_RAW_MASK) {
        if(NULL == sg_camera_manage.raw_frame_queue) {
            TUYA_CALL_ERR_RETURN(tal_queue_create_init(&(sg_camera_manage.raw_frame_queue),\
                                                     sizeof(CAMERA_MSG_T), CAMERA_RAW_FRAME_BUFF_CNT));
        }
    
        if(NULL == sg_camera_manage.raw_thrd) {
            THREAD_CFG_T thread_cfg = {8192, THREAD_PRIO_1, "raw_flow_task", 0};
            TUYA_CALL_ERR_RETURN(tal_thread_create_and_start(&(sg_camera_manage.raw_thrd), NULL, NULL,\
                                                             __raw_flow_task, NULL, &thread_cfg));
        }
    }

    if(out_fmt & TDL_IMG_FMT_ENCODED_MASK) {
        if(NULL == sg_camera_manage.encoded_frame_queue) {
            TUYA_CALL_ERR_RETURN(tal_queue_create_init(&(sg_camera_manage.encoded_frame_queue),\
                                                     sizeof(CAMERA_MSG_T), CAMERA_RAW_FRAME_BUFF_CNT));
        }
    
        if(NULL == sg_camera_manage.encoded_thrd) {
            THREAD_CFG_T thread_cfg = {8192, THREAD_PRIO_1, "encoded_flow_task", 0};
            TUYA_CALL_ERR_RETURN(tal_thread_create_and_start(&(sg_camera_manage.encoded_thrd), NULL, NULL,\
                                                             __encoded_flow_task, NULL, &thread_cfg));
        }
    }

    return OPRT_OK;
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
 * @brief Initializes frame buffers, sets up callbacks, and opens the camera device
 * @param camera_hdl Camera handle
 * @param cfg Pointer to camera configuration structure
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid,
 *         or other error codes on initialization failure
 */
OPERATE_RET tdl_camera_dev_open(TDL_CAMERA_HANDLE_T camera_hdl,  TDL_CAMERA_CFG_T *cfg)
{
    OPERATE_RET rt = OPRT_OK;
    CAMERA_DEVICE_T *camera_dev = NULL;
    uint32_t raw_buf_len = 0;
    uint32_t         raw_count   = CAMERA_RAW_FRAME_BUFF_CNT;

    if(NULL == camera_hdl || NULL == cfg) {
        return OPRT_INVALID_PARM;
    }

    camera_dev = (CAMERA_DEVICE_T *)camera_hdl;

    TUYA_CALL_ERR_RETURN(__camera_manage_init(cfg->out_fmt));

    if (cfg->width == 0U || cfg->height == 0U || (uint64_t)cfg->width * cfg->height * 3U > UINT32_MAX) {
        return OPRT_INVALID_PARM;
    }
    raw_buf_len = __camera_raw_frame_size(cfg);
    if (camera_dev->raw_pool_inited && raw_buf_len > camera_dev->raw_capacity) {
        return OPRT_BUFFER_NOT_ENOUGH;
    }
#if defined(ENABLE_CAMERA_PHOTO) && ENABLE_CAMERA_PHOTO == 1
    /* Latest, capture and a source pinned during snapshot copy can coexist. */
    if (raw_count < 3U) {
        raw_count = 3U;
    }
#endif
    camera_dev->get_frame_handle_cb = cfg->get_frame_handle_cb;

    /* The pool belongs to the registered device, not to one session. */
    if(cfg->out_fmt & TDL_IMG_FMT_RAW_MASK) {
        if(!camera_dev->raw_pool_inited) {
            TUYA_CALL_ERR_RETURN(__camera_frame_node_init(&camera_dev->raw_frame_node_list, raw_count, raw_buf_len));
            camera_dev->raw_pool_inited = true;
            camera_dev->raw_capacity    = raw_buf_len;
        }
        camera_dev->get_raw_frame_cb = cfg->get_frame_cb;
    }

    if(cfg->out_fmt & TDL_IMG_FMT_ENCODED_MASK) {
        uint32_t encoded_buf_len = (raw_buf_len * CAMERA_ENCODE_MIN_COMP_PCT + 99) / 100;
        if(!camera_dev->encoded_pool_inited) {
            TUYA_CALL_ERR_RETURN(__camera_frame_node_init(&camera_dev->encoded_frame_node_list, \
                                                          CAMERA_ENCODE_FRAME_BUFF_CNT, encoded_buf_len));
            camera_dev->encoded_pool_inited = true;
        }
        camera_dev->get_encoded_frame_cb = cfg->get_encoded_frame_cb;
    }

    ++camera_dev->session;
    camera_dev->info.fps     = cfg->fps;
    camera_dev->info.width   = cfg->width;
    camera_dev->info.height  = cfg->height;
    camera_dev->info.out_fmt = cfg->out_fmt;

    if(camera_dev->intfs.open) {
        TDD_CAMERA_OPEN_CFG_T open_cfg = {0};

        open_cfg.fps     = camera_dev->info.fps;
        open_cfg.width   = camera_dev->info.width;
        open_cfg.height  = camera_dev->info.height;
        open_cfg.out_fmt = camera_dev->info.out_fmt;
        open_cfg.defer_start = cfg->defer_start;

        memcpy(&open_cfg.encoded_quality, &cfg->encoded_quality, sizeof(TUYA_DVP_ENCODED_QUALITY));

        TUYA_CALL_ERR_RETURN(camera_dev->intfs.open(camera_dev->tdd_hdl, &open_cfg));

        camera_dev->is_open = true;
        camera_dev->is_streaming = !cfg->defer_start;
    }

    return OPRT_OK;
}

OPERATE_RET tdl_camera_dev_start(TDL_CAMERA_HANDLE_T camera_hdl)
{
    CAMERA_DEVICE_T *camera_dev = (CAMERA_DEVICE_T *)camera_hdl;
    OPERATE_RET      rt         = OPRT_OK;
    TDD_CAMERA_FRAME_T *stale   = NULL;

    if (camera_dev == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (!camera_dev->is_open) {
        return OPRT_RESOURCE_NOT_READY;
    }
    if (camera_dev->is_streaming) {
        return OPRT_OK;
    }

    /* Drop any queued frames from an earlier session before allowing new
     * callbacks to reach the application. */
    tal_mutex_lock(camera_dev->mutex);
    ++camera_dev->session;
    stale = camera_dev->latest;
    camera_dev->latest = NULL;
    camera_dev->is_streaming = true;
    tal_mutex_unlock(camera_dev->mutex);
    if (stale != NULL) {
        tdl_camera_release_tdd_frame(camera_dev->tdd_hdl, stale);
    }

    if (camera_dev->intfs.start != NULL) {
        rt = camera_dev->intfs.start(camera_dev->tdd_hdl);
        if (rt != OPRT_OK) {
            tal_mutex_lock(camera_dev->mutex);
            camera_dev->is_streaming = false;
            ++camera_dev->session;
            tal_mutex_unlock(camera_dev->mutex);
        }
    }
    return rt;
}

OPERATE_RET tdl_camera_dev_stop(TDL_CAMERA_HANDLE_T camera_hdl)
{
    CAMERA_DEVICE_T *camera_dev = (CAMERA_DEVICE_T *)camera_hdl;
    TDD_CAMERA_FRAME_T *stale   = NULL;
    OPERATE_RET      rt         = OPRT_OK;

    if (camera_dev == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (!camera_dev->is_open || !camera_dev->is_streaming) {
        return OPRT_OK;
    }

    tal_mutex_lock(camera_dev->mutex);
    camera_dev->is_streaming = false;
    ++camera_dev->session;
    stale = camera_dev->latest;
    camera_dev->latest = NULL;
    tal_mutex_unlock(camera_dev->mutex);
    if (stale != NULL) {
        tdl_camera_release_tdd_frame(camera_dev->tdd_hdl, stale);
    }

    for (;;) {
        if (!camera_dev->photo_busy) {
            break;
        }
        tal_system_sleep(1U);
    }

    if (camera_dev->intfs.stop != NULL) {
        rt = camera_dev->intfs.stop(camera_dev->tdd_hdl);
    }
    return rt;
}

/**
 * @brief Stop the camera's output, leaving the device open
 * @param camera_hdl Camera handle
 * @return OPRT_OK on success
 *
 * The frame pool is left standing: nothing records where a node is between
 * create_tdd_frame and release_tdd_frame, so no moment here is a safe one to
 * free them in.
 */
OPERATE_RET tdl_camera_dev_close(TDL_CAMERA_HANDLE_T camera_hdl)
{
    CAMERA_DEVICE_T *camera_dev = (CAMERA_DEVICE_T *)camera_hdl;
    OPERATE_RET      stop_rt    = OPRT_OK;

    if (NULL == camera_dev) {
        return OPRT_INVALID_PARM;
    }
    if (false == camera_dev->is_open) {
        return OPRT_OK;
    }

    stop_rt = tdl_camera_dev_stop(camera_dev);

    /* Cleared first, so queued frames drain without reaching a closed app. */
    tal_mutex_lock(camera_dev->mutex);
    camera_dev->is_open = false;
    ++camera_dev->session;
    TDD_CAMERA_FRAME_T *latest = camera_dev->latest;
    camera_dev->latest         = NULL;
    tal_mutex_unlock(camera_dev->mutex);
    if (latest != NULL) {
        tdl_camera_release_tdd_frame(camera_dev->tdd_hdl, latest);
    }
    for (;;) {
        if (!camera_dev->photo_busy) {
            break;
        }
        tal_system_sleep(1U);
    }

    if (camera_dev->intfs.close) {
        OPERATE_RET close_rt = camera_dev->intfs.close(camera_dev->tdd_hdl);
        return close_rt != OPRT_OK ? close_rt : stop_rt;
    }

    return stop_rt;
}

/**
 * @brief Register a camera device
 * @brief Creates and registers a new camera device with the management system
 * @param name Camera device name
 * @param tdd_hdl TDD camera device handle
 * @param intfs Pointer to camera interface functions structure
 * @param dev_info Pointer to camera device information structure
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid,
 *         OPRT_MALLOC_FAILED on memory allocation failure
 */
OPERATE_RET tdl_camera_device_register(char *name, TDD_CAMERA_DEV_HANDLE_T tdd_hdl, \
                                       TDD_CAMERA_INTFS_T *intfs, TDD_CAMERA_DEV_INFO_T *dev_info)
{
    CAMERA_DEVICE_T *camera_dev = NULL;

    if (NULL == name || NULL == tdd_hdl || NULL == intfs || NULL == dev_info) {
        return OPRT_INVALID_PARM;
    }

    NEW_LIST_NODE(CAMERA_DEVICE_T, camera_dev);
    if (NULL == camera_dev) {
        return OPRT_MALLOC_FAILED;
    }
    memset(camera_dev, 0, sizeof(CAMERA_DEVICE_T));
    OPERATE_RET rt = tal_mutex_create_init(&camera_dev->mutex);
    if (rt != OPRT_OK) {
        FreeNode(camera_dev);
        return rt;
    }

    strncpy(camera_dev->name, name, CAMERA_DEV_NAME_MAX_LEN);

    camera_dev->info.type        = dev_info->type;
    camera_dev->info.max_fps     = dev_info->max_fps;
    camera_dev->info.max_width   = dev_info->max_width;
    camera_dev->info.max_height  = dev_info->max_height;
    camera_dev->info.supported_fmts = dev_info->supported_fmts;
    camera_dev->info.yuv_order   = dev_info->yuv_order;

    INIT_LIST_HEAD(&(camera_dev->raw_frame_node_list));
    INIT_LIST_HEAD(&(camera_dev->encoded_frame_node_list));

    PR_DEBUG("raw_frame_node_list:%p next:%p pre:%p", &camera_dev->raw_frame_node_list, \
            camera_dev->raw_frame_node_list.next,camera_dev->raw_frame_node_list.prev);

    camera_dev->tdd_hdl = tdd_hdl;

    memcpy(&camera_dev->intfs, intfs, sizeof(TDD_CAMERA_INTFS_T));

    tuya_list_add(&camera_dev->node, &sg_camera_list);

    return OPRT_OK;
}

/**
 * @brief Create a TDD frame from frame node pool
 * @brief Allocates a frame from the appropriate pool (raw or encoded) based on format
 * @param tdd_hdl TDD camera device handle
 * @param fmt Frame format enumeration
 * @return Pointer to TDD frame structure, or NULL if no frame available or device not found
 */
TDD_CAMERA_FRAME_T *tdl_camera_create_tdd_frame(TDD_CAMERA_DEV_HANDLE_T tdd_hdl, TUYA_FRAME_FMT_E fmt)
{
    CAMERA_DEVICE_T *camera_dev = NULL;
    struct tuya_list_head *pframe_list = NULL;
    CAMERA_FRAME_NODE_T *pnode = NULL;

    camera_dev = __find_camera_device_from_tdd(tdd_hdl);
    if (NULL == camera_dev) {
        return NULL;
    }

    tal_mutex_lock(camera_dev->mutex);

    pframe_list = (false == __is_camera_frame_encoded(fmt)) ? \
                    &camera_dev->raw_frame_node_list : &camera_dev->encoded_frame_node_list;

    if(tuya_list_empty(pframe_list)) {
        tal_mutex_unlock(camera_dev->mutex);
        return NULL;
    }

    pnode = tuya_list_entry(pframe_list->next, CAMERA_FRAME_NODE_T, node);

    tuya_list_del(&pnode->node);

    pnode->refs                = 1U;
    pnode->tdd_frame.frame.fmt = fmt;
    /* Restore buffer capacity for driver-side size checks. */
    pnode->tdd_frame.frame.data_len = pnode->buf_len;

    tal_mutex_unlock(camera_dev->mutex);

    return &pnode->tdd_frame;
}

/**
 * @brief Release TDD frame back to frame node pool
 * @brief Returns a frame to the appropriate pool (raw or encoded) and resets frame data
 * @param tdd_hdl TDD camera device handle
 * @param frame Pointer to TDD frame structure to release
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
    tal_mutex_lock(camera_dev->mutex);

    pframe_list = (false == __is_camera_frame_encoded(frame->frame.fmt)) ? \
                  &camera_dev->raw_frame_node_list : &camera_dev->encoded_frame_node_list;

    pnode = (CAMERA_FRAME_NODE_T *)frame->sys_param;

    if (pnode->refs == 0U || --pnode->refs != 0U) {
        tal_mutex_unlock(camera_dev->mutex);
        return;
    }
    tuya_list_add_tail(&pnode->node, pframe_list);

    frame->frame.id = 0;
    frame->frame.is_complete = 0;
    frame->frame.data_len = 0;
    frame->frame.width = 0;
    frame->frame.height = 0;
    frame->frame.total_frame_len = 0;

    tal_mutex_unlock(camera_dev->mutex);

    return;
}

/**
 * @brief Post TDD frame to processing queue
 * @brief Sends a frame to the appropriate processing queue (raw or encoded) for callback handling
 * @param tdd_hdl TDD camera device handle
 * @param frame Pointer to TDD frame structure to post
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid,
 *         OPRT_COM_ERROR if queue or device not found
 */
OPERATE_RET tdl_camera_post_tdd_frame(TDD_CAMERA_DEV_HANDLE_T tdd_hdl, TDD_CAMERA_FRAME_T *frame)
{
    CAMERA_MSG_T msg;
    QUEUE_HANDLE queue;
    CAMERA_DEVICE_T *camera_dev = NULL;

    if(NULL == frame || NULL == tdd_hdl) {
        return OPRT_INVALID_PARM;
    }

    if(NULL == frame->sys_param) {
        return OPRT_INVALID_PARM;
    }

    queue = (false == __is_camera_frame_encoded(frame->frame.fmt)) ? \
                sg_camera_manage.raw_frame_queue : sg_camera_manage.encoded_frame_queue;
    if(NULL == queue) {
        return OPRT_COM_ERROR;
    }

    camera_dev = __find_camera_device_from_tdd(tdd_hdl);
    if (NULL == camera_dev) {
        return OPRT_COM_ERROR;
    }
    if (tal_mutex_lock(camera_dev->mutex) != OPRT_OK) {
        return OPRT_COM_ERROR;
    }
    bool ready = camera_dev->is_open && camera_dev->is_streaming;
    uint32_t session = camera_dev->session;
    tal_mutex_unlock(camera_dev->mutex);
    if (!ready) {
        return OPRT_RESOURCE_NOT_READY;
    }

    msg.tdd_frame = frame;
    msg.dev       = camera_dev;
    msg.session   = session;

    return tal_queue_post(queue, &msg, 0);
}

#if defined(ENABLE_CAMERA_PHOTO) && ENABLE_CAMERA_PHOTO == 1
#ifndef CAMERA_PHOTO_MAX_BYTES
#define CAMERA_PHOTO_MAX_BYTES 262144U
#endif
typedef struct {
    TDL_CAMERA_FRAME_HANDLE_T yuv;
    TDL_CAMERA_FRAME_HANDLE_T jpeg;
    TDL_CAMERA_PHOTO_TRANSFORM_E transform;
    uint8_t *strip;
    uint32_t strip_start;
} CAMERA_PHOTO_IO;

enum { PHOTO_STRIP_ROWS = 8 };

/* Reverse packed pairs and exchange only their luma samples, keeping U and V in place. */
static void __photo_mirror(uint8_t *row, uint32_t len, unsigned luma)
{
    for (uint32_t i = luma; i < len; i += 4U) {
        uint8_t tmp = row[i];
        row[i] = row[i + 2U];
        row[i + 2U] = tmp;
    }
    for (uint32_t left = 0, right = len - 4U; left < right; left += 4U, right -= 4U) {
        uint8_t pair[4];
        memcpy(pair, row + left, 4U);
        memcpy(row + left, row + right, 4U);
        memcpy(row + right, pair, 4U);
    }
}

/* Read eight source columns at a time. Two neighboring source rows become
 * one horizontal pair, so average their chroma for the new sampling axis. */
static OPERATE_RET __photo_rotate_strip(CAMERA_PHOTO_IO *io, uint32_t first)
{
    const TDL_CAMERA_FRAME_INFO_T *info = &io->yuv->info;
    uint32_t count = info->width - first;
    if (count > PHOTO_STRIP_ROWS) count = PHOTO_STRIP_ROWS;
    unsigned luma = info->yuv_order == TUYA_YUV422_YUYV ? 0U : 1U;
    uint8_t rows[2][PHOTO_STRIP_ROWS * 2U];
    for (uint32_t y = 0; y < info->height; y += 2U) {
        for (unsigned i = 0; i < 2U; ++i) {
            uint32_t offset = (info->height - 1U - y - i) * info->stride + first * 2U;
            OPERATE_RET rt = tdl_camera_frame_read(io->yuv, offset, rows[i], count * 2U);
            if (rt != OPRT_OK) return rt;
        }
        for (uint32_t x = 0; x < count; ++x) {
            uint8_t *out = io->strip + (x * info->height + y) * 2U;
            unsigned uv = (x & ~1U) * 2U + (1U - luma);
            out[luma] = rows[0][x * 2U + luma];
            out[luma + 2U] = rows[1][x * 2U + luma];
            out[1U - luma] = (rows[0][uv] + rows[1][uv] + 1U) / 2U;
            out[3U - luma] = (rows[0][uv + 2U] + rows[1][uv + 2U] + 1U) / 2U;
        }
    }
    io->strip_start = first;
    return OPRT_OK;
}

static OPERATE_RET __photo_read(void *arg, uint32_t offset, void *dst, uint32_t len)
{
    CAMERA_PHOTO_IO *io = arg;
    const TDL_CAMERA_FRAME_INFO_T *info = &io->yuv->info;
    if (io->strip != NULL) {
        uint32_t stride = info->height * 2U;
        uint32_t row = offset / stride;
        if (len != stride || offset % stride || row >= info->width) return OPRT_INVALID_PARM;
        uint32_t first = row - row % PHOTO_STRIP_ROWS;
        if (io->strip_start != first) {
            OPERATE_RET rt = __photo_rotate_strip(io, first);
            if (rt != OPRT_OK) return rt;
        }
        memcpy(dst, io->strip + (row - first) * stride, stride);
        return OPRT_OK;
    }
    OPERATE_RET rt = tdl_camera_frame_read(io->yuv, offset, dst, len);
    if (rt == OPRT_OK && io->transform == TDL_CAMERA_PHOTO_MIRROR_X) {
        if (len == 0U || len % 4U) return OPRT_INVALID_PARM;
        __photo_mirror(dst, len, info->yuv_order == TUYA_YUV422_YUYV ? 0U : 1U);
    }
    return rt;
}

static OPERATE_RET __photo_write(void *arg, const void *src, uint32_t len)
{
    CAMERA_PHOTO_IO *io = arg;
    return tdl_camera_frame_append(io->jpeg, src, len);
}
#endif

OPERATE_RET tdl_camera_take_photo(TDL_CAMERA_HANDLE_T camera, const TDL_CAMERA_PHOTO_CFG_T *cfg,
                                  TDL_CAMERA_FRAME_HANDLE_T *out_photo)
{
    if (out_photo == NULL) {
        return OPRT_INVALID_PARM;
    }
    *out_photo = NULL;
    if (camera == NULL || cfg == NULL || cfg->quality == 0U || cfg->quality > 100U ||
        (unsigned)cfg->transform > TDL_CAMERA_PHOTO_ROTATE_90_CW) {
        return OPRT_INVALID_PARM;
    }
#if defined(ENABLE_CAMERA_PHOTO) && ENABLE_CAMERA_PHOTO == 1
    CAMERA_DEVICE_T    *dev = camera;
    CAMERA_PHOTO_IO     io  = {0};
    TDD_CAMERA_FRAME_T *capture;
    OPERATE_RET         rt;
    BOOL_T              self = FALSE;
    if (sg_camera_manage.raw_thrd != NULL) {
        tal_thread_is_self(sg_camera_manage.raw_thrd, &self);
        if (self) {
            return OPRT_INVALID_PARM;
        }
    }
    tal_mutex_lock(dev->mutex);
    if (dev->photo_busy) {
        tal_mutex_unlock(dev->mutex);
        return OPRT_EXCEED_UPPER_LIMIT;
    }
    capture = dev->latest;
    if (!dev->is_open || !dev->is_streaming || capture == NULL) {
        tal_mutex_unlock(dev->mutex);
        return OPRT_RESOURCE_NOT_READY;
    }
    dev->photo_busy = true;
    ++((CAMERA_FRAME_NODE_T *)capture->sys_param)->refs;
    tal_mutex_unlock(dev->mutex);

    struct tdl_camera_frame borrowed = __camera_borrow(dev, capture);
    rt                               = tdl_camera_frame_create(borrowed.info.data_len, &io.yuv);
    if (rt == OPRT_OK) {
        rt = tdl_camera_frame_copy(io.yuv, &borrowed);
    }
    tdl_camera_release_tdd_frame(dev->tdd_hdl, capture);
    if (rt == OPRT_OK) {
        rt = tdl_camera_frame_create(CAMERA_PHOTO_MAX_BYTES, &io.jpeg);
    }
    bool rotate = cfg->transform == TDL_CAMERA_PHOTO_ROTATE_90_CW;
    io.transform = cfg->transform;
    if (rt == OPRT_OK && rotate) {
        if ((io.yuv->info.width | io.yuv->info.height) & 1U) {
            rt = OPRT_INVALID_PARM;
        } else {
            io.strip_start = UINT32_MAX;
            io.strip = tal_malloc(PHOTO_STRIP_ROWS * io.yuv->info.height * 2U);
            if (io.strip == NULL) rt = OPRT_MALLOC_FAILED;
        }
    }
    if (rt == OPRT_OK) {
        TAL_IMAGE_JPEG_ENCODE_T encoder = {
            .width   = rotate ? io.yuv->info.height : io.yuv->info.width,
            .height  = rotate ? io.yuv->info.width : io.yuv->info.height,
            .stride  = rotate ? io.yuv->info.height * 2U : io.yuv->info.stride,
            .order   = io.yuv->info.yuv_order,
            .quality = cfg->quality,
            .context = &io,
            .read    = __photo_read,
            .write   = __photo_write,
        };
        rt = tal_image_jpeg_encode_yuv422(&encoder);
    }
    if (rt == OPRT_OK) {
        uint32_t len           = io.jpeg->info.data_len;
        uint32_t capacity      = io.jpeg->info.capacity;
        io.jpeg->info          = io.yuv->info;
        if (rotate) {
            io.jpeg->info.width = io.yuv->info.height;
            io.jpeg->info.height = io.yuv->info.width;
        }
        io.jpeg->info.fmt      = TUYA_FRAME_FMT_JPEG;
        io.jpeg->info.stride   = 0U;
        io.jpeg->info.data_len = len;
        io.jpeg->info.capacity = capacity;
        *out_photo             = io.jpeg;
    } else if (io.jpeg != NULL) {
        tdl_camera_frame_release(io.jpeg);
    }
    if (io.strip != NULL) tal_free(io.strip);
    if (io.yuv != NULL) {
        tdl_camera_frame_release(io.yuv);
    }
    dev->photo_busy = false;
    return rt;
#else
    return OPRT_NOT_SUPPORTED;
#endif
}
