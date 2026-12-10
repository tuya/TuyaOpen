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

typedef struct {
    TUYA_MIPI_CSI_BOARD_CFG_T   board_cfg;            /**< Sensor wiring; an all-zero value means platform-managed */
    TUYA_CAMERA_FRAME_CFG_T     sensor_cfg;           /**< native or requested sensor cfg */
    uint16_t                    max_width;            /**< 0 = sensor_cfg.width */
    uint16_t                    max_height;           /**< 0 = sensor_cfg.height */
    uint16_t                    max_fps;              /**< 0 = sensor_cfg.fps */
    TDL_CAMERA_FMT_E            supported_raw_fmts;   /**< 0 = TDL_CAMERA_FMT_YUV422 */
    TDL_CAMERA_FMT_E            supported_enc_fmts;   /**< 0 = no encoded output */
    bool                        allow_dual_stream;    /**< 1 raw + 1 encoded stream may run together */
    uint32_t                    raw_max_frame_bytes;  /**< 0 = max_width * max_height * 2 */
    uint32_t                    encoded_max_au_bytes; /**< 0 = max_width * max_height / 2 */
    TUYA_FRAME_FMT_E            pull_fmt;             /**< ch1 source format; 0 = TUYA_FRAME_FMT_YUV420 */
    uint32_t                    h264_gop;             /**< ch3 I-frame interval; 0 = encoder default */
    TUYA_ENCODE_BITRATE_LEVEL_E h264_level;           /**< ch3 bitrate level; 0 = encoder default */
    bool                        mirror;
    bool                        flip;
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
