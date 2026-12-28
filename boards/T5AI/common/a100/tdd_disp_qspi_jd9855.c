/**
 * @file tdd_disp_qspi_jd9855.c
 * @brief JD9855 QSPI display driver implementation
 *
 * Reuses the generic QSPI display registration API (tdd_disp_qspi_device_register)
 * with a JD9855-specific initialization sequence and frame-based refresh config.
 *
 * The init sequence is ported from the TuyaOS wukong_ai reference project
 * (lcd_qspi_jd9855.c), re-encoded into the SDK byte-stream format:
 *   [total_len][sleep_ms][cmd][data...], terminated by 0x00.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tuya_cloud_types.h"
#include "tal_api.h"

#include "tdd_display_qspi.h"
#include "tdd_disp_jd9855.h"

const uint8_t cJD9855_INIT_SEQ[] = {
    /* 0xDE, 0x00 */
    2,
    0,
    0xDE,
    0x00,
    /* 0xDF, 0x98, 0x55 */
    3,
    0,
    0xDF,
    0x98,
    0x55,
    /* 0xB2, 0x30 */
    2,
    0,
    0xB2,
    0x30,
    /* 0xB7, 0x01, 0x39, 0x01, 0x61 */
    5,
    0,
    0xB7,
    0x01,
    0x39,
    0x01,
    0x61,
    /* 0xBB, 6 bytes */
    7,
    0,
    0xBB,
    0x1B,
    0x64,
    0xE4,
    0x36,
    0x3E,
    0xF3,
    /* 0xBC, 4 bytes */
    5,
    0,
    0xBC,
    0x00,
    0x18,
    0xF3,
    0xC0,
    /* 0xC0, 2 bytes */
    3,
    0,
    0xC0,
    0x22,
    0x24,
    /* 0xC3, 11 bytes */
    12,
    0,
    0xC3,
    0x00,
    0x02,
    0x23,
    0x0B,
    0x08,
    0x47,
    0x08,
    0x04,
    0x62,
    0x30,
    0x30,
    /* 0xC4, 11 bytes */
    12,
    0,
    0xC4,
    0x40,
    0x00,
    0xAD,
    0x68,
    0x44,
    0x05,
    0x05,
    0x16,
    0x44,
    0x05,
    0x05,
    /* 0xC8, 32 bytes */
    33,
    0,
    0xC8,
    0x3F,
    0x31,
    0x28,
    0x23,
    0x24,
    0x27,
    0x22,
    0x23,
    0x22,
    0x21,
    0x1D,
    0x12,
    0x0D,
    0x08,
    0x04,
    0x02,
    0x3F,
    0x31,
    0x28,
    0x23,
    0x24,
    0x27,
    0x22,
    0x23,
    0x22,
    0x21,
    0x1D,
    0x12,
    0x0D,
    0x08,
    0x04,
    0x02,
    /* 0xD3, 2 bytes */
    3,
    0,
    0xD3,
    0x28,
    0x13,
    /* 0xD7, 2 bytes */
    3,
    0,
    0xD7,
    0x00,
    0x04,
    /* 0xD9, 6 bytes */
    7,
    0,
    0xD9,
    0x00,
    0x00,
    0xFF,
    0x00,
    0xF0,
    0x00,
    /* 0xDE, 0x01 */
    2,
    0,
    0xDE,
    0x01,
    /* 0xB7, 8 bytes */
    9,
    0,
    0xB7,
    0x13,
    0xE7,
    0x64,
    0x39,
    0x06,
    0x36,
    0x18,
    0x18,
    /* 0xBE, 0x00 */
    2,
    0,
    0xBE,
    0x00,
    /* 0xC1, 4 bytes */
    5,
    0,
    0xC1,
    0x04,
    0x4A,
    0x90,
    0x08,
    /* 0xC2, 4 bytes */
    5,
    0,
    0xC2,
    0x00,
    0x16,
    0xDA,
    0xE7,
    /* 0xC7, 6 bytes */
    7,
    0,
    0xC7,
    0x00,
    0x00,
    0x0C,
    0x3C,
    0x0C,
    0x3C,
    /* 0xC8, 6 bytes */
    7,
    0,
    0xC8,
    0x00,
    0x00,
    0x0B,
    0x3C,
    0x0C,
    0x3C,
    /* 0xC9, 5 bytes */
    6,
    0,
    0xC9,
    0x00,
    0x0A,
    0x08,
    0x06,
    0x04,
    /* 0xCA, 5 bytes */
    6,
    0,
    0xCA,
    0x1E,
    0x1F,
    0x10,
    0x17,
    0x18,
    /* 0xCB, 5 bytes */
    6,
    0,
    0xCB,
    0x01,
    0x0B,
    0x09,
    0x07,
    0x05,
    /* 0xCC, 5 bytes */
    6,
    0,
    0xCC,
    0x1E,
    0x1F,
    0x11,
    0x17,
    0x18,
    /* 0xCD, 5 bytes */
    6,
    0,
    0xCD,
    0x31,
    0x25,
    0x27,
    0x29,
    0x2B,
    /* 0xCE, 5 bytes */
    6,
    0,
    0xCE,
    0x3F,
    0x3E,
    0x21,
    0x37,
    0x38,
    /* 0xCF, 5 bytes */
    6,
    0,
    0xCF,
    0x30,
    0x24,
    0x26,
    0x28,
    0x2A,
    /* 0xD0, 5 bytes */
    6,
    0,
    0xD0,
    0x3F,
    0x3E,
    0x20,
    0x37,
    0x38,
    /* 0xD1, 5 bytes */
    6,
    0,
    0xD1,
    0x08,
    0x30,
    0xA5,
    0xDD,
    0x30,
    /* 0xD3, 6 bytes */
    7,
    0,
    0xD3,
    0x3B,
    0x0A,
    0x00,
    0x00,
    0x00,
    0x00,
    /* 0xD4, 6 bytes */
    7,
    0,
    0xD4,
    0x67,
    0x00,
    0x00,
    0x01,
    0x00,
    0x01,
    /* 0xD5, 7 bytes */
    8,
    0,
    0xD5,
    0x10,
    0x10,
    0x05,
    0x05,
    0x0F,
    0x94,
    0x26,
    /* 0xD6, 3 bytes */
    4,
    0,
    0xD6,
    0x00,
    0x00,
    0x40,
    /* 0xD7, 3 bytes */
    4,
    0,
    0xD7,
    0x03,
    0x8F,
    0x20,
    /* 0xDE, 0x02 */
    2,
    0,
    0xDE,
    0x02,
    /* 0xB6, 0x1C */
    2,
    0,
    0xB6,
    0x1C,
    /* 0xDE, 0x00 */
    2,
    0,
    0xDE,
    0x00,
    /* 0x4D, 0x00 */
    2,
    0,
    0x4D,
    0x00,
    /* 0x4E, 0x00 */
    2,
    0,
    0x4E,
    0x00,
    /* 0x4F, 0x00 */
    2,
    0,
    0x4F,
    0x00,
    /* 0x4C, 0x01 */
    2,
    0,
    0x4C,
    0x01,
    /* delay 10ms (original: .r=0x00, .v={0x0a}, .len=0xff) */
    1,
    10,
    0x00,
    /* 0x4C, 0x00 */
    2,
    0,
    0x4C,
    0x00,
    /* 0x2A, 4 bytes (Column Address Set) */
    5,
    0,
    0x2A,
    0x00,
    0x00,
    0x01,
    0x67,
    /* 0x2B, 4 bytes (Row Address Set) */
    5,
    0,
    0x2B,
    0x00,
    0x00,
    0x01,
    0x67,
    /* 0x35, 0 bytes (Tearing Effect Line OFF, original .len=0) */
    1,
    0,
    0x35,
    /* 0x36, 0x00 (Memory Access Control) */
    2,
    0,
    0x36,
    0x00,
    /* 0x3A, 0x55 (Pixel Format 16bpp RGB565) */
    2,
    0,
    0x3A,
    0x55,
    /* 0xDE, 0x01 */
    2,
    0,
    0xDE,
    0x01,
    /* 0xE7, 0x0E */
    2,
    0,
    0xE7,
    0x0E,
    /* 0xDE, 0x02 */
    2,
    0,
    0xDE,
    0x02,
    /* 0xBA, 0x32, 0x01 */
    3,
    0,
    0xBA,
    0x32,
    0x01,
    /* 0xDE, 0x00 */
    2,
    0,
    0xDE,
    0x00,
    /* 0x11, sleep 120ms (Sleep Out) */
    1,
    120,
    0x11,
    /* 0x29, sleep 120ms (Display ON) */
    1,
    120,
    0x29,
    /* Terminator */
    0,
};

static TDD_DISP_QSPI_CFG_T sg_disp_qspi_cfg = {
    .cfg =
        {
            .refresh_method = QSPI_REFRESH_BY_FRAME,
            .pixel_pre_cmd =
                {
                    .cmd        = JD9855_WRITE_COLOR,
                    .addr[0]    = JD9855_ADDR_0,
                    .addr[1]    = JD9855_ADDR_1,
                    .addr[2]    = JD9855_ADDR_2,
                    .addr_size  = JD9855_ADDR_LEN,
                    .cmd_lines  = TUYA_QSPI_1WIRE,
                    .addr_lines = TUYA_QSPI_1WIRE,
                },
            .has_vram  = false,
            .cmd_caset = JD9855_CASET,
            .cmd_raset = JD9855_RASET,
            .cmd_ramwr = JD9855_WRITE_REG,
        },
    .is_swap  = false,
    .init_seq = cJD9855_INIT_SEQ,
};

OPERATE_RET tdd_disp_qspi_jd9855_set_init_seq(const uint8_t *init_seq)
{
    if (NULL == init_seq) {
        return OPRT_INVALID_PARM;
    }

    sg_disp_qspi_cfg.init_seq = init_seq;

    return OPRT_OK;
}

OPERATE_RET tdd_disp_qspi_jd9855_register(char *name, DISP_QSPI_DEVICE_CFG_T *dev_cfg)
{
    if (NULL == name || NULL == dev_cfg) {
        return OPRT_INVALID_PARM;
    }

    PR_NOTICE("tdd_disp_qspi_jd9855_register: %s", name);

    sg_disp_qspi_cfg.cfg.width    = dev_cfg->width;
    sg_disp_qspi_cfg.cfg.height   = dev_cfg->height;
    sg_disp_qspi_cfg.cfg.x_offset = dev_cfg->x_offset;
    sg_disp_qspi_cfg.cfg.y_offset = dev_cfg->y_offset;

    sg_disp_qspi_cfg.cfg.pixel_fmt = dev_cfg->pixel_fmt;
    sg_disp_qspi_cfg.cfg.port      = dev_cfg->port;
    sg_disp_qspi_cfg.cfg.freq_hz   = dev_cfg->spi_clk;
    sg_disp_qspi_cfg.cfg.rst_pin   = dev_cfg->rst_pin;
    sg_disp_qspi_cfg.rotation      = dev_cfg->rotation;

    memcpy(&sg_disp_qspi_cfg.power, &dev_cfg->power, sizeof(TUYA_DISPLAY_IO_CTRL_T));
    memcpy(&sg_disp_qspi_cfg.bl, &dev_cfg->bl, sizeof(TUYA_DISPLAY_BL_CTRL_T));

    return tdd_disp_qspi_device_register(name, &sg_disp_qspi_cfg);
}
