/**
 * @file tdd_disp_mipi_jd9165t.h
 * @brief JD9165T MIPI-DSI panel driver header (1024x600, 4 lanes).
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __TDD_DISP_MIPI_JD9165T_H__
#define __TDD_DISP_MIPI_JD9165T_H__

#include "tuya_cloud_types.h"
#include "tdd_display_mipi.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Override the built-in JD9165T init sequence.
 *
 * @param cmds Static command table.
 * @param num  Number of entries in @p cmds.
 * @return OPRT_OK on success, OPRT_INVALID_PARM on invalid arguments.
 */
OPERATE_RET tdd_disp_mipi_jd9165t_set_init_cmds(const TDD_DISP_MIPI_INIT_CMD_T *cmds, uint16_t num);

/**
 * @brief Register a JD9165T 1024x600 4-lane MIPI-DSI panel with the bus driver.
 *
 * @param name Display device name.
 * @param io   Board wiring description; NULL is rejected.
 * @return OPRT_OK on success, or error code on failure.
 */
OPERATE_RET tdd_disp_mipi_jd9165t_register(char *name, const TDD_DISP_MIPI_BOARD_IO_T *io);

#ifdef __cplusplus
}
#endif

#endif /* __TDD_DISP_MIPI_JD9165T_H__ */
