/**
 * @file tkl_mipi_csi.h
 * @brief TKL MIPI-CSI camera abstraction interface
 * @version 0.1
 * @date 2026-04-09
 *
 * @copyright Copyright 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __TKL_MIPI_CSI_H__
#define __TKL_MIPI_CSI_H__

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Board-specific MIPI-CSI sensor wiring. */
typedef struct {
    TUYA_I2C_NUM_E   port;
    TUYA_GPIO_NUM_E  scl;
    TUYA_GPIO_NUM_E  sda;
    TUYA_GPIO_CTRL_T reset;
    TUYA_GPIO_CTRL_T power_ctrl;
    TUYA_GPIO_NUM_E  clk;
} TUYA_MIPI_CSI_BOARD_CFG_T;

#define TUYA_MIPI_CSI_BOARD_CFG_INIT_DEFAULT                                  \
    {                                                                         \
        .port       = TUYA_I2C_NUM_0,                                         \
        .scl        = TUYA_GPIO_NUM_MAX,                                      \
        .sda        = TUYA_GPIO_NUM_MAX,                                      \
        .reset      = {TUYA_GPIO_NUM_MAX, TUYA_GPIO_LEVEL_HIGH},              \
        .power_ctrl = {TUYA_GPIO_NUM_MAX, TUYA_GPIO_LEVEL_HIGH},              \
        .clk        = TUYA_GPIO_NUM_MAX,                                      \
    }
/** MIPI-CSI camera initialization configuration (board wiring + sensor + outputs). */
typedef struct {
    TUYA_MIPI_CSI_BOARD_CFG_T board_cfg;
    TUYA_CAMERA_FRAME_CFG_T   sensor_cfg;

    uint8_t                  output_num;
    TUYA_MEDIA_OUTPUT_CFG_T  *outputs;
    TUYA_CAMERA_EVENT_CB      event_cb;
    void                    *event_arg;
} TUYA_MIPI_CSI_BASE_CFG_T;

/**
 * @brief Initialize MIPI-CSI sensor and output pipelines (deep-copies outputs).
 * @param[in] cfg Camera configuration.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_init(const TUYA_MIPI_CSI_BASE_CFG_T *cfg);

/**
 * @brief Start streaming on all configured output channels.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_start(void);

/**
 * @brief Stop streaming while keeping the sensor initialized.
 * @note Stop pull threads before calling; OPRT_OK guarantees no new push callbacks.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_stop(void);

/**
 * @brief Stop streaming, power down sensor, and release all camera resources.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_deinit(void);

/**
 * @brief Reconfigure output resolution for one channel.
 * @param[in] channel Output channel.
 * @param[in] width   Target width in pixels.
 * @param[in] height  Target height in pixels.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_set_pp(TUYA_CAMERA_FRAME_CHANNEL_E channel, uint16_t width, uint16_t height);

/**
 * @brief Set H.264 encoder bitrate in bps (ch3).
 * @param[in] bitrate Target bitrate in bps.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_set_bitrate(uint32_t bitrate);

/**
 * @brief Set H.264 I-frame interval (ch3, applied while stopped; 0 = default).
 * @param[in] gop GOP size in frames.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_set_gop(uint32_t gop);

/**
 * @brief Request an immediate random-access IDR frame with SPS/PPS (ch3).
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_force_idr(void);

/**
 * @brief Set or clear an OSD overlay on ch2/ch3 (NULL data clears).
 * @param[in] channel Target channel (ch2 or ch3).
 * @param[in] osd     Overlay descriptor.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_set_osd(TUYA_CAMERA_FRAME_CHANNEL_E channel, const TUYA_OSD_T *osd);

/**
 * @brief Pull one frame from a pull-mode channel (release via buf->free_cb).
 * @param[in]  channel    Pull channel (e.g. ch1).
 * @param[out] out        Receives frame descriptor pointer.
 * @param[in]  timeout_ms Timeout in ms (0 = non-blocking).
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_get_frame(TUYA_CAMERA_FRAME_CHANNEL_E channel, TUYA_MEDIA_BUF_T **out, uint32_t timeout_ms);

/**
 * @brief Resume a previously cancelled output channel.
 * @param[in] channel Channel to resume.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_resume_channel(TUYA_CAMERA_FRAME_CHANNEL_E channel);

/**
 * @brief Cancel one output channel while keeping other channels running.
 * @param[in] channel Channel to cancel.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_cancel_channel(TUYA_CAMERA_FRAME_CHANNEL_E channel);

/**
 * @brief Set horizontal mirror and vertical flip at runtime.
 * @param[in] hmirror TRUE to mirror horizontally.
 * @param[in] vflip   TRUE to flip vertically.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_set_mirror_flip(BOOL_T hmirror, BOOL_T vflip);

/**
 * @brief Query current horizontal mirror and vertical flip state.
 * @param[out] hmirror Optional horizontal mirror output.
 * @param[out] vflip   Optional vertical flip output.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_get_mirror_flip(BOOL_T *hmirror, BOOL_T *vflip);

/**
 * @brief Read ISP exposure-normalized luminance.
 * @param[out] luminance Receives luminance value.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_get_exposure_luminance(uint32_t *luminance);

/**
 * @brief Switch ISP output between grayscale and color.
 * @param[in] enable TRUE for grayscale, FALSE for color.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_set_color_to_gray(BOOL_T enable);

/**
 * @brief Enable or disable ISP night-gamma curve.
 * @param[in] enable TRUE to enable night gamma, FALSE for normal curve.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_csi_set_night_gamma(BOOL_T enable);

#ifdef __cplusplus
}
#endif

#endif /* __TKL_MIPI_CSI_H__ */
