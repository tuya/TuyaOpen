/**
 * @file tdd_camera_mipi_csi.h
 * @brief TDD MIPI-CSI camera driver built on standard tkl_mipi_csi.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __TDD_CAMERA_MIPI_CSI_H__
#define __TDD_CAMERA_MIPI_CSI_H__

#include "tuya_cloud_types.h"
#include "tdl_camera_driver.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    TUYA_CAMERA_FRAME_CFG_T sensor_cfg; /**< native or requested sensor cfg */
    uint16_t                max_width;  /**< 0 = sensor_cfg.width */
    uint16_t                max_height; /**< 0 = sensor_cfg.height */
    uint16_t                max_fps;    /**< 0 = sensor_cfg.fps */
    TUYA_FRAME_FMT_E        pull_fmt;   /**< 0 = TUYA_FRAME_FMT_YUV420 */
    bool                    mirror;
    bool                    flip;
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
