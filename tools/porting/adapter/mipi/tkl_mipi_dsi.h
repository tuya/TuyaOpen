/**
 * @file tkl_mipi_dsi.h
 * @brief TKL MIPI-DSI / DPU display abstraction interface
 * @version 0.1
 * @date 2026-04-09
 *
 * @copyright Copyright 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __TKL_MIPI_H__
#define __TKL_MIPI_H__

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Framebuffer and completion callback submitted to tkl_mipi_dsi_flush(). */
typedef struct {
    uint8_t *buffer;
    void (*free_cb)(void *frame_buff);
} tkl_mipi_dsi_flush_frame_t;

/**
 * @brief Select compressed or uncompressed framebuffer input mode.
 * @param[in] decompress TRUE for compressed input, FALSE for raw pixels.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_dsi_set_input_mode(BOOL_T decompress);

/**
 * @brief Initialize MIPI-DSI bus and display controller.
 * @param[in] base_cfg Panel timing (clk in Hz), lanes, and pixel format.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_dsi_init(const TUYA_MIPI_BASE_CFG_T *base_cfg);

/**
 * @brief Stop display DMA and release the controller.
 * @note Returning OPRT_OK guarantees DMA and all free_cb callbacks are quiescent.
 * @return OPRT_OK on success, or error code (retryable on failure).
 */
OPERATE_RET tkl_mipi_dsi_deinit(void);

/**
 * @brief Send one MIPI-DSI DCS/generic command to the panel.
 * @param[in] cmd   Command byte.
 * @param[in] param Optional payload bytes.
 * @param[in] size  Payload length in bytes.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_dsi_tx_cmd(uint8_t cmd, const void *param, uint32_t size);

/**
 * @brief Submit one framebuffer for display scanout.
 * @param[in] frame Framebuffer and optional free_cb (invoked once per accepted frame).
 * @note Only OPRT_INVALID_PARM / OPRT_RESOURCE_NOT_READY leave ownership with caller.
 * @return OPRT_OK on success, or error code.
 */
OPERATE_RET tkl_mipi_dsi_flush(tkl_mipi_dsi_flush_frame_t *frame);

#ifdef __cplusplus
}
#endif

#endif
