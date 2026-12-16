/**
 * @file tdd_camera_mipi_csi.h
 * @brief TDD MIPI-CSI camera driver built on standard tkl_mipi_csi.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __TDD_CAMERA_MIPI_CSI_H__
#define __TDD_CAMERA_MIPI_CSI_H__

#include "tuya_cloud_types.h"
#include "tkl_mipi_csi.h"
#include "tdl_camera_driver.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief H.264 encoder parameters (ch3).
 *
 * Every field is "0 = let the encoder decide", so a zero-initialised
 * configuration keeps the previous default behaviour.
 */
typedef struct {
    uint32_t                    gop;   /**< I-frame interval; 0 = encoder default */
    TUYA_ENCODE_BITRATE_LEVEL_E level; /**< bitrate level; 0 = encoder default */
} TDD_CAMERA_MIPI_CSI_H264_PARAM_T;

/**
 * @brief JPEG encoder parameters (ch3).
 *
 * Every field is "0 = let the encoder decide".
 */
typedef struct {
    uint16_t quality; /**< 1..100 still-picture quality; 0 = encoder default */
} TDD_CAMERA_MIPI_CSI_JPEG_PARAM_T;

/**
 * @brief Encoder parameters, one member per encoded format.
 *
 * The member that is read is the one matching the encoded stream actually
 * opened, so a board may keep the union zeroed and still get encoder defaults.
 * A device that advertises both H.264 and JPEG selects the matching member per
 * session; the JPEG policy always programs gop/level as 0, so an H.264-only
 * field can never leak into a JPEG stream.
 */
typedef union {
    TDD_CAMERA_MIPI_CSI_H264_PARAM_T h264;
    TDD_CAMERA_MIPI_CSI_JPEG_PARAM_T jpeg;
} TDD_CAMERA_MIPI_CSI_ENC_CFG_T;

/**
 * @brief MIPI-CSI camera registration configuration.
 *
 * Configuration is split along the boundary between what the platform owns and
 * what an external sensor needs:
 *
 *  - board_cfg: sensor wiring (I2C bus, reset, power, MCLK). An all-zero value
 *    means "platform managed": the platform drives the sensor through its own
 *    static board path, so the driver must not touch any pin. Setting any pin
 *    asks the driver to own that pin, which only platforms that implement
 *    generic sensor bring-up accept; the others reject the request instead of
 *    silently ignoring it.
 *  - sensor_cfg / pull_fmt: external-sensor description (native geometry and
 *    the raw pixel format ch1 delivers). Leave zero to inherit the geometry
 *    and format requested by open().
 *  - enc_cfg: encoder tuning for the encoded stream, per format.
 */
typedef struct {
    TUYA_MIPI_CSI_BOARD_CFG_T     board_cfg;            /**< Sensor wiring; an all-zero value means platform-managed */
    TUYA_CAMERA_FRAME_CFG_T       sensor_cfg;           /**< native or requested sensor cfg */
    uint16_t                      max_width;            /**< 0 = sensor_cfg.width */
    uint16_t                      max_height;           /**< 0 = sensor_cfg.height */
    uint16_t                      max_fps;        /**< 0 = sensor_cfg.fps */
    TDL_CAMERA_FMT_E              supported_fmts; /**< 0 = TDL_CAMERA_FMT_YUV422 */
    TUYA_FRAME_FMT_E              pull_fmt;       /**< ch1 source format; 0 = TUYA_FRAME_FMT_YUV420 */
    TDD_CAMERA_MIPI_CSI_ENC_CFG_T enc_cfg;              /**< ch3 encoder tuning; all-zero = encoder defaults */
    bool                          mirror;
    bool                          flip;
} TDD_CAMERA_MIPI_CSI_CFG_T;

/**
 * @brief Register a MIPI-CSI camera device with TDL camera manager.
 *
 * @param name Camera device name (e.g. "camera").
 * @param cfg  MIPI-CSI sensor & output configuration.
 * @return OPRT_OK on success, or error code on failure.
 */
OPERATE_RET tdd_camera_mipi_csi_register(char *name, const TDD_CAMERA_MIPI_CSI_CFG_T *cfg);

#ifdef __cplusplus
}
#endif

#endif /* __TDD_CAMERA_MIPI_CSI_H__ */
