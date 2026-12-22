/**
 * @file tdd_disp_jd9855.h
 * @brief Header file for JD9855 QSPI display driver interface
 *
 * This file provides the interface definitions for the JD9855 QSPI display controller.
 * JD9855 is a 360x360 RGB565 QSPI display controller. The driver reuses the generic
 * QSPI display registration API (tdd_disp_qspi_device_register) with a JD9855-specific
 * initialization sequence and pixel pre-command configuration.
 *
 * The init sequence is ported from the TuyaOS wukong_ai reference project
 * (lcd_qspi_jd9855.c) and re-encoded into the SDK byte-stream format:
 *   [total_len][sleep_ms][cmd][data...], terminated by 0x00.
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 */

#ifndef __TDD_DISP_JD9855_H__
#define __TDD_DISP_JD9855_H__

#include "tuya_cloud_types.h"
#include "tdd_disp_type.h"

#ifdef __cplusplus
extern "C" {
#endif

/* JD9855 register command definitions (from reference driver) */
#define JD9855_WRITE_REG            0x02    /* command used to write a register */
#define JD9855_WRITE_COLOR          0x32    /* command used to refresh pixel data */

/* Pixel pre-command address bytes: {0x00, 0x2C, 0x00}, 3 bytes, 1-wire */
#define JD9855_ADDR_LEN             3
#define JD9855_ADDR_0               0x00
#define JD9855_ADDR_1               0x2C
#define JD9855_ADDR_2               0x00

/* JD9855 standard MIPI-DBI commands */
#define JD9855_CASET                0x2A    /* Column Address Set */
#define JD9855_RASET                0x2B    /* Row Address Set */
#define JD9855_RAMWR                0x3A    /* used as ramwr slot in base cfg */

/**
 * @brief Sets a custom initialization sequence for the JD9855 display
 * @param init_seq Pointer to the initialization sequence byte stream
 *                 (format: [total_len][sleep_ms][cmd][data...], terminated by 0x00)
 * @return OPERATE_RET OPRT_OK on success, OPRT_INVALID_PARM if init_seq is NULL
 */
OPERATE_RET tdd_disp_qspi_jd9855_set_init_seq(const uint8_t *init_seq);

/**
 * @brief Registers the JD9855 QSPI display device with the display driver
 * @param name Device name to register
 * @param dev_cfg Pointer to the QSPI device configuration structure
 * @return OPERATE_RET OPRT_OK on success, OPRT_INVALID_PARM if parameters are NULL
 */
OPERATE_RET tdd_disp_qspi_jd9855_register(char *name, DISP_QSPI_DEVICE_CFG_T *dev_cfg);

#ifdef __cplusplus
}
#endif

#endif /* __TDD_DISP_JD9855_H__ */
