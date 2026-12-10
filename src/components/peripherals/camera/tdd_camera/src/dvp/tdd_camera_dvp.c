/**
 * @file tdd_camera_dvp.c
 * @brief DVP (Digital Video Port) camera driver implementation
 *
 * This file implements the DVP camera driver, including frame buffer management,
 * DVP hardware initialization, camera device registration, and frame processing
 * callbacks. It provides the core functionality for DVP camera sensor integration.
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 *
 */

#include "tuya_cloud_types.h"
#include "tal_api.h"

#include "tkl_dvp.h"
#include "tkl_gpio.h"

#include "tdd_camera_dvp.h"

/***********************************************************
************************macro define************************
***********************************************************/
#define TDD_DVP_ENCODED_AU_FALLBACK_BYTES (256U * 1024U)


/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef struct {
    TDD_DVP_SR_CFG_T          sensor;
    TDD_DVP_SR_INTFS_T        intfs;
    TUYA_DVP_CFG_T            dvp_cfg;
    TUYA_CAMERA_PPI_E         ppi;      /* last geometry, for the setup replay */
    uint16_t                  fps;
    bool                      is_inited;
}CAMERA_DVP_DEV_T;

/***********************************************************
***********************variable define**********************
***********************************************************/
static CAMERA_DVP_DEV_T *sg_dvp_dev = NULL;

/***********************************************************
***********************function define**********************
***********************************************************/
OPERATE_RET __tdd_dvp_setup_callback(void *args)
{
    CAMERA_DVP_DEV_T     *dev = sg_dvp_dev;
    TDD_DVP_SR_USR_CFG_T *usr = NULL;
    OPERATE_RET           rt  = OPRT_OK;

    (void)args;
    (void)rt;

    if (NULL == dev) {
        return OPRT_COM_ERROR;
    }
    usr = &dev->sensor.usr_cfg;

    /* The platform calls this once the sensor clock and its frame receiver are
     * up; replay reset, tables and geometry so the first frame it sees starts
     * at a frame head. */
    if (dev->intfs.rst) {
        TUYA_CALL_ERR_RETURN(dev->intfs.rst(&usr->rst, dev->intfs.arg));
    }
    if (dev->intfs.init) {
        TUYA_CALL_ERR_RETURN(dev->intfs.init(&usr->i2c, dev->intfs.arg));
    }
    if (dev->intfs.set_ppi) {
        TUYA_CALL_ERR_RETURN(dev->intfs.set_ppi(&usr->i2c, dev->ppi, dev->fps, dev->intfs.arg));
    }

    return OPRT_OK;
}

/**
 * @brief Allocate frame buffer for DVP frame management
 * @param fmt Frame format enumeration
 * @return Pointer to DVP frame management structure, or NULL on failure
 */
static TUYA_DVP_FRAME_MANAGE_T *__tdd_dvp_frame_manage_malloc(TUYA_FRAME_FMT_E fmt, void *args)
{
    TDD_CAMERA_FRAME_T *tdd_frame;
    TUYA_DVP_FRAME_MANAGE_T *dvp_frame;

    tdd_frame = tdl_camera_create_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)sg_dvp_dev, fmt);
    if(NULL == tdd_frame) {
        dvp_frame = NULL;
        goto __EXIT;
    }

    if(sizeof(TUYA_DVP_FRAME_MANAGE_T) > sizeof(tdd_frame->rsv)) {
        tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)sg_dvp_dev, tdd_frame);
        dvp_frame = NULL;
        goto __EXIT;
    }

    dvp_frame = (TUYA_DVP_FRAME_MANAGE_T *)(tdd_frame->rsv);
    memset(dvp_frame, 0x00, sizeof(TUYA_DVP_FRAME_MANAGE_T));

    dvp_frame->frame_fmt = fmt;
    dvp_frame->data      = tdd_frame->frame.data;
    dvp_frame->data_len  = tdd_frame->frame.data_len;

    dvp_frame->arg = (void *)tdd_frame;

__EXIT:
    return dvp_frame;
}

/**
 * @brief Frame post handler for DVP hardware interrupt
 * @brief WARNING: This is hardware interrupt handler for T5, do not use PR_xxx here!
 * @param dvp_frame Pointer to DVP frame management structure
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid
 */
static OPERATE_RET __tdd_dvp_frame_post_handler(TUYA_DVP_FRAME_MANAGE_T *dvp_frame, void *args)
{
    TDD_CAMERA_FRAME_T *tdd_frame = NULL;
    OPERATE_RET         rt        = OPRT_OK;

    if(NULL == dvp_frame || NULL == dvp_frame->arg) {
        return OPRT_INVALID_PARM;
    }

    tdd_frame = (TDD_CAMERA_FRAME_T *)dvp_frame->arg;

    tdd_frame->frame.id              = dvp_frame->frame_id;
    tdd_frame->frame.is_i_frame      = dvp_frame->is_i_frame;
    tdd_frame->frame.is_complete     = dvp_frame->is_frame_complete;
    tdd_frame->frame.width           = dvp_frame->width;
    tdd_frame->frame.height          = dvp_frame->height;
    tdd_frame->frame.data_len        = dvp_frame->data_len;
    tdd_frame->frame.total_frame_len = dvp_frame->total_frame_len;

    rt = tdl_camera_try_post_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)sg_dvp_dev, tdd_frame);
    if(rt != OPRT_OK) {
        tdl_camera_release_tdd_frame((TDD_CAMERA_DEV_HANDLE_T)sg_dvp_dev, tdd_frame);
    }

    return rt;
}

/**
 * @brief Initialize DVP camera device
 * @param dev Pointer to DVP camera device structure
 * @param cfg Pointer to camera open configuration structure
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid
 */
static OPERATE_RET __tdd_camera_dvp_init(CAMERA_DVP_DEV_T *dev, TDD_CAMERA_OPEN_CFG_T *cfg) 
{
    OPERATE_RET rt = OPRT_OK;

    if(NULL == dev || NULL == cfg) {
        return OPRT_INVALID_PARM;
    }

    switch(cfg->out_fmt) {
        case TDL_CAMERA_FMT_YUV422:
            dev->dvp_cfg.output_mode = TUYA_CAMERA_OUTPUT_YUV422;
        break;
        case TDL_CAMERA_FMT_JPEG:
            dev->dvp_cfg.output_mode = TUYA_CAMERA_OUTPUT_JPEG;
        break;
        case TDL_CAMERA_FMT_H264:
            dev->dvp_cfg.output_mode = TUYA_CAMERA_OUTPUT_H264;
        break;
        case TDL_CAMERA_FMT_JPEG_YUV422_BOTH:
            dev->dvp_cfg.output_mode = TUYA_CAMERA_OUTPUT_JPEG_YUV422_BOTH;
        break;
        case TDL_CAMERA_FMT_H264_YUV422_BOTH:
            dev->dvp_cfg.output_mode = TUYA_CAMERA_OUTPUT_H264_YUV422_BOTH;
        break;
        default:
            PR_ERR("unsupported frame format: %d", cfg->out_fmt);
            return OPRT_INVALID_PARM;
    }

    dev->dvp_cfg.width     = cfg->width;
    dev->dvp_cfg.height    = cfg->height;
    dev->dvp_cfg.fps       = cfg->fps;
    dev->dvp_cfg.inter_cfg.sensor_clk = dev->sensor.usr_cfg.clk;
    dev->dvp_cfg.inter_cfg.setup_cb = __tdd_dvp_setup_callback;
    dev->dvp_cfg.inter_cfg.assign_cb = __tdd_dvp_frame_manage_malloc;
    dev->dvp_cfg.inter_cfg.post_cb = __tdd_dvp_frame_post_handler;
    dev->dvp_cfg.inter_cfg.cb_param = NULL;

    memcpy(&dev->dvp_cfg.encoded_quality, &cfg->encoded_quality, sizeof(TUYA_DVP_ENCODED_QUALITY));

    TUYA_CALL_ERR_RETURN(tkl_dvp_init(&dev->dvp_cfg));
    tkl_dvp_stop(); /* output is open()'s to enable */

    return OPRT_OK;
}

/**
 * @brief Open DVP camera device
 * @param device DVP camera device handle
 * @param cfg Pointer to camera open configuration structure
 * @return OPRT_OK on success, error code otherwise
 */
static OPERATE_RET __tdd_camera_dvp_open(TDD_CAMERA_DEV_HANDLE_T device, TDD_CAMERA_OPEN_CFG_T *cfg)
{
    OPERATE_RET rt = OPRT_OK;
    CAMERA_DVP_DEV_T *dvp_dev = (CAMERA_DVP_DEV_T *)device;
    TUYA_GPIO_BASE_CFG_T gpio_cfg = {.direct = TUYA_GPIO_OUTPUT};
    TDD_DVP_SR_USR_CFG_T *p_usr_cfg = NULL;

    if(NULL == device || NULL == cfg) {
        return OPRT_INVALID_PARM;
    }

    sg_dvp_dev = dvp_dev;
    p_usr_cfg  = &(dvp_dev->sensor.usr_cfg);

    /* Power, I2C, reset and the sensor's registers are board state, not session
     * state: bring them up once and let open/close be start/stop. */
    if(dvp_dev->is_inited) {
        return tkl_dvp_start();
    }

    if(p_usr_cfg->i2c.port < TUYA_I2C_NUM_MAX) {
        TUYA_CALL_ERR_RETURN(tdd_dvp_i2c_init(&p_usr_cfg->i2c));
    }

	if (p_usr_cfg->pwr.pin < TUYA_GPIO_NUM_MAX) {
		gpio_cfg.level = p_usr_cfg->pwr.active_level;
		tkl_gpio_init(p_usr_cfg->pwr.pin, &gpio_cfg);
        PR_NOTICE("dvp pwr on:%d", p_usr_cfg->pwr.pin);
	}

    if(dvp_dev->intfs.rst) {
        TUYA_CALL_ERR_RETURN(dvp_dev->intfs.rst(&p_usr_cfg->rst, dvp_dev->intfs.arg));
    }
    
    TUYA_CALL_ERR_RETURN(__tdd_camera_dvp_init(dvp_dev, cfg));

    if(dvp_dev->intfs.init) {
        TUYA_CALL_ERR_RETURN(dvp_dev->intfs.init(&p_usr_cfg->i2c, dvp_dev->intfs.arg));
    }

    if(dvp_dev->intfs.set_ppi) {
        TUYA_CAMERA_PPI_E ppi = (TUYA_CAMERA_PPI_E)((cfg->width << 16) | cfg->height);

        dvp_dev->ppi = ppi;
        dvp_dev->fps = cfg->fps;
        TUYA_CALL_ERR_RETURN(dvp_dev->intfs.set_ppi(&p_usr_cfg->i2c, ppi, cfg->fps, dvp_dev->intfs.arg));
    }

    dvp_dev->is_inited = true;

    return tkl_dvp_start();
}

/**
 * @brief Close DVP camera device
 * @param device DVP camera device handle
 * @return OPRT_NOT_SUPPORTED (function not implemented)
 */
static OPERATE_RET __tdd_camera_dvp_close(TDD_CAMERA_DEV_HANDLE_T device)
{
    if(NULL == device) {
        return OPRT_INVALID_PARM;
    }
    /* Stop, not teardown - tkl_dvp_deinit belongs to shutting the board down. */
    return tkl_dvp_stop();
}

/**
 * @brief Change the H.264 encoder target bitrate while streaming
 * @param device DVP camera device handle
 * @param kbps target bitrate in kbps
 * @return OPRT_OK when accepted, OPRT_RESOURCE_NOT_READY when the encoder is
 *         still applying a previous request, or another error code
 */
static OPERATE_RET __tdd_camera_dvp_set_bitrate(TDD_CAMERA_DEV_HANDLE_T device, uint32_t kbps)
{
    if (NULL == device || 0 == kbps) {
        return OPRT_INVALID_PARM;
    }
    return tkl_dvp_set_h264_bitrate(kbps);
}

/**
 * @brief Register a DVP camera device
 * @param name Camera device name
 * @param sr_cfg Pointer to DVP sensor configuration structure
 * @param sr_intfs Pointer to DVP sensor interface functions structure
 * @return OPRT_OK on success, OPRT_INVALID_PARM if parameters are invalid,
 *         OPRT_MALLOC_FAILED on memory allocation failure
 */
OPERATE_RET tdl_camera_dvp_device_register(char *name, TDD_DVP_SR_CFG_T *sr_cfg, TDD_DVP_SR_INTFS_T *sr_intfs)
{
    CAMERA_DVP_DEV_T *dvp_dev = NULL;
    TDD_CAMERA_DEV_INFO_T dev_info = {0};
    uint64_t raw_bytes = 0;
    uint64_t encoded_bytes = 0;

    if(NULL == name || NULL == sr_cfg) {
        return OPRT_INVALID_PARM;
    }

    dvp_dev = (CAMERA_DVP_DEV_T *)tal_malloc(sizeof(CAMERA_DVP_DEV_T));
    if(NULL == dvp_dev) {
        return OPRT_MALLOC_FAILED;
    }
    memset(dvp_dev, 0, sizeof(CAMERA_DVP_DEV_T));

    memcpy(&dvp_dev->sensor, sr_cfg,   sizeof(TDD_DVP_SR_CFG_T));
    memcpy(&dvp_dev->intfs,  sr_intfs, sizeof(TDD_DVP_SR_INTFS_T));

    dev_info.type       = TDL_CAMERA_DVP;
    dev_info.max_fps    = sr_cfg->max_fps;
    dev_info.max_width  = sr_cfg->max_width;
    dev_info.max_height = sr_cfg->max_height;
    /* Platform DVP encoder accepts raw YUV422, hardware JPEG and H264
     * (see __tdd_camera_dvp_open output_mode switch). */
    dev_info.supported_raw_fmts = TDL_CAMERA_FMT_YUV422;
    dev_info.supported_enc_fmts = TDL_CAMERA_FMT_JPEG | TDL_CAMERA_FMT_H264;
    dev_info.supported_fmts     = dev_info.supported_raw_fmts | dev_info.supported_enc_fmts;
    dev_info.allow_dual_stream  = true;

    raw_bytes = (uint64_t)sr_cfg->max_width * sr_cfg->max_height * 2U;
    dev_info.raw_max_frame_bytes = (raw_bytes > UINT32_MAX) ? UINT32_MAX : (uint32_t)raw_bytes;

    encoded_bytes = (uint64_t)sr_cfg->max_width * sr_cfg->max_height / 2U;
    if (encoded_bytes == 0) {
        encoded_bytes = TDD_DVP_ENCODED_AU_FALLBACK_BYTES;
    }
    if (encoded_bytes > UINT32_MAX) {
        encoded_bytes = UINT32_MAX;
    }
    dev_info.encoded_max_au_bytes = (uint32_t)encoded_bytes;

    TDD_CAMERA_INTFS_T camera_intfs = {
        .open        = __tdd_camera_dvp_open,
        .close       = __tdd_camera_dvp_close,
        .set_bitrate = __tdd_camera_dvp_set_bitrate,
    };

    return tdl_camera_device_register(name, (TDD_CAMERA_DEV_HANDLE_T)dvp_dev, &camera_intfs, &dev_info);
}