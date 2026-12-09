/**
 * @file tdd_disp_mipi_st7701s.c
 * @brief ST7701S MIPI-DSI panel driver (480x800, 2 lanes, 60 Hz).
 *
 * Panel timing and DCS init sequence matching AC792N_Develop_Board.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"

#if defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)

#include "tdd_disp_mipi_st7701s.h"

/***********************************************************
***********************variable define**********************
***********************************************************/
static const uint8_t c_cmd_ff_bk0[]  = {0x77, 0x01, 0x00, 0x00, 0x10};
static const uint8_t c_cmd_c0[]      = {0x63, 0x00};
static const uint8_t c_cmd_c1[]      = {0x11, 0x02};
static const uint8_t c_cmd_c2[]      = {0x31, 0x08};
static const uint8_t c_cmd_cc[]      = {0x10};
static const uint8_t c_cmd_b0[]      = {0x00, 0x05, 0x0F, 0x0D, 0x13, 0x07, 0x01, 0x08,
                                        0x09, 0x1E, 0x05, 0x12, 0x10, 0xB2, 0x2F, 0x18};
static const uint8_t c_cmd_b1[]      = {0x00, 0x0F, 0x17, 0x0C, 0x0D, 0x05, 0x01, 0x08,
                                        0x08, 0x1E, 0x05, 0x13, 0x11, 0xB2, 0x2F, 0x18};
static const uint8_t c_cmd_ff_bk1[]  = {0x77, 0x01, 0x00, 0x00, 0x11};
static const uint8_t c_cmd_b1_b0[]   = {0x8C};
static const uint8_t c_cmd_b1_b1[]   = {0x5D};
static const uint8_t c_cmd_b1_b2[]   = {0x07};
static const uint8_t c_cmd_b1_b3[]   = {0x80};
static const uint8_t c_cmd_b1_b7a[]  = {0x47};
static const uint8_t c_cmd_b1_b7b[]  = {0x85};
static const uint8_t c_cmd_b1_b8[]   = {0x20};
static const uint8_t c_cmd_b1_b9[]   = {0x10};
static const uint8_t c_cmd_b1_c1[]   = {0x78};
static const uint8_t c_cmd_b1_c2[]   = {0x78};
static const uint8_t c_cmd_b1_d0[]   = {0x88};
static const uint8_t c_cmd_e0[]      = {0x00, 0x00, 0x02};
static const uint8_t c_cmd_e1[]      = {0x08, 0x00, 0x0A, 0x00, 0x07, 0x00, 0x09, 0x00, 0x00, 0x33, 0x33};
static const uint8_t c_cmd_e2[]      = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
static const uint8_t c_cmd_e3[]      = {0x00, 0x00, 0x33, 0x33};
static const uint8_t c_cmd_e4[]      = {0x44, 0x44};
static const uint8_t c_cmd_e5[]      = {0x0E, 0x60, 0xA0, 0xA0, 0x10, 0x60, 0xA0, 0xA0,
                                        0x0A, 0x60, 0xA0, 0xA0, 0x0C, 0x60, 0xA0, 0xA0};
static const uint8_t c_cmd_e6[]      = {0x00, 0x00, 0x33, 0x33};
static const uint8_t c_cmd_e7[]      = {0x44, 0x44};
static const uint8_t c_cmd_e8[]      = {0x0D, 0x60, 0xA0, 0xA0, 0x0F, 0x60, 0xA0, 0xA0,
                                        0x09, 0x60, 0xA0, 0xA0, 0x0B, 0x60, 0xA0, 0xA0};
static const uint8_t c_cmd_eb[]      = {0x02, 0x01, 0xE4, 0xE4, 0x44, 0x00, 0x40};
static const uint8_t c_cmd_ec[]      = {0x02, 0x01};
static const uint8_t c_cmd_ed[]      = {0xAB, 0x89, 0x76, 0x54, 0x01, 0xFF, 0xFF, 0xFF,
                                        0xFF, 0xFF, 0xFF, 0x10, 0x45, 0x67, 0x98, 0xBA};
static const uint8_t c_cmd_ff_exit[] = {0x77, 0x01, 0x00, 0x00, 0x00};

static const TDD_DISP_MIPI_INIT_CMD_T c_st7701s_init_cmds[] = {
    {0xFF, 0, c_cmd_ff_bk0, sizeof(c_cmd_ff_bk0)},
    {0xC0, 0, c_cmd_c0, sizeof(c_cmd_c0)},
    {0xC1, 0, c_cmd_c1, sizeof(c_cmd_c1)},
    {0xC2, 0, c_cmd_c2, sizeof(c_cmd_c2)},
    {0xCC, 0, c_cmd_cc, sizeof(c_cmd_cc)},
    {0xB0, 0, c_cmd_b0, sizeof(c_cmd_b0)},
    {0xB1, 0, c_cmd_b1, sizeof(c_cmd_b1)},
    {0xFF, 0, c_cmd_ff_bk1, sizeof(c_cmd_ff_bk1)},
    {0xB0, 0, c_cmd_b1_b0, sizeof(c_cmd_b1_b0)},
    {0xB1, 0, c_cmd_b1_b1, sizeof(c_cmd_b1_b1)},
    {0xB2, 0, c_cmd_b1_b2, sizeof(c_cmd_b1_b2)},
    {0xB3, 0, c_cmd_b1_b3, sizeof(c_cmd_b1_b3)},
    {0xB7, 0, c_cmd_b1_b7a, sizeof(c_cmd_b1_b7a)},
    {0xB7, 0, c_cmd_b1_b7b, sizeof(c_cmd_b1_b7b)},
    {0xB8, 0, c_cmd_b1_b8, sizeof(c_cmd_b1_b8)},
    {0xB9, 0, c_cmd_b1_b9, sizeof(c_cmd_b1_b9)},
    {0xC1, 0, c_cmd_b1_c1, sizeof(c_cmd_b1_c1)},
    {0xC2, 0, c_cmd_b1_c2, sizeof(c_cmd_b1_c2)},
    {0xD0, 100, c_cmd_b1_d0, sizeof(c_cmd_b1_d0)},
    {0xE0, 0, c_cmd_e0, sizeof(c_cmd_e0)},
    {0xE1, 0, c_cmd_e1, sizeof(c_cmd_e1)},
    {0xE2, 0, c_cmd_e2, sizeof(c_cmd_e2)},
    {0xE3, 0, c_cmd_e3, sizeof(c_cmd_e3)},
    {0xE4, 0, c_cmd_e4, sizeof(c_cmd_e4)},
    {0xE5, 0, c_cmd_e5, sizeof(c_cmd_e5)},
    {0xE6, 0, c_cmd_e6, sizeof(c_cmd_e6)},
    {0xE7, 0, c_cmd_e7, sizeof(c_cmd_e7)},
    {0xE8, 0, c_cmd_e8, sizeof(c_cmd_e8)},
    {0xEB, 0, c_cmd_eb, sizeof(c_cmd_eb)},
    {0xEC, 0, c_cmd_ec, sizeof(c_cmd_ec)},
    {0xED, 0, c_cmd_ed, sizeof(c_cmd_ed)},
    {0xFF, 0, c_cmd_ff_exit, sizeof(c_cmd_ff_exit)},
    {0x11, 120, NULL, 0},
    {0x29, 0, NULL, 0},
};

static const TDD_DISP_MIPI_PANEL_T c_st7701s_panel = {
    .width             = 480,
    .height            = 800,
    .lanes             = 2,
    .fps               = 60,
    .pixel_fmt         = TUYA_PIXEL_FMT_RGB565,
    .hsync_pulse_width = 8,
    .hsync_back_porch  = 84,
    .hsync_front_porch = 88,
    .vsync_pulse_width = 4,
    .vsync_back_porch  = 8,
    .vsync_front_porch = 20,
    .reset_delay_ms    = {10, 10, 10},
    .init_cmds         = c_st7701s_init_cmds,
    .init_cmds_num     = CNTSOF(c_st7701s_init_cmds),
    .has_vram          = false,
};

static const TDD_DISP_MIPI_INIT_CMD_T *sg_override_cmds     = NULL;
static uint16_t                        sg_override_cmds_num = 0;

/***********************************************************
***********************function define**********************
***********************************************************/
OPERATE_RET tdd_disp_mipi_st7701s_set_init_cmds(const TDD_DISP_MIPI_INIT_CMD_T *cmds, uint16_t num)
{
    if (cmds == NULL || num == 0) {
        return OPRT_INVALID_PARM;
    }
    sg_override_cmds     = cmds;
    sg_override_cmds_num = num;
    return OPRT_OK;
}

OPERATE_RET tdd_disp_mipi_st7701s_register(char *name, const TDD_DISP_MIPI_BOARD_IO_T *io)
{
    if (name == NULL || io == NULL) {
        return OPRT_INVALID_PARM;
    }

    TDD_DISP_MIPI_CFG_T mipi;
    memset(&mipi, 0, sizeof(mipi));

    mipi.cfg.clk               = 414000000U;
    mipi.cfg.n_lanes           = c_st7701s_panel.lanes;
    mipi.cfg.width             = c_st7701s_panel.width;
    mipi.cfg.height            = c_st7701s_panel.height;
    mipi.cfg.pixel_fmt         = c_st7701s_panel.pixel_fmt;
    mipi.cfg.hsync_pulse_width = c_st7701s_panel.hsync_pulse_width;
    mipi.cfg.hsync_back_porch  = c_st7701s_panel.hsync_back_porch;
    mipi.cfg.hsync_front_porch = c_st7701s_panel.hsync_front_porch;
    mipi.cfg.vsync_pulse_width = c_st7701s_panel.vsync_pulse_width;
    mipi.cfg.vsync_back_porch  = c_st7701s_panel.vsync_back_porch;
    mipi.cfg.vsync_front_porch = c_st7701s_panel.vsync_front_porch;

    mipi.reset            = io->reset;
    mipi.power            = io->power;
    mipi.bl               = io->bl;
    mipi.rotation         = io->rotation;
    mipi.is_swap          = io->is_swap;
    mipi.input_decompress = io->input_decompress;
    mipi.has_vram         = c_st7701s_panel.has_vram;
    mipi.gpio_drive_cap   = io->gpio_drive_cap;
    mipi.max_inflight     = io->max_inflight;

    for (uint8_t i = 0; i < 3; i++) {
        mipi.reset_delay_ms[i] =
            (io->reset_delay_ms[i] != 0) ? io->reset_delay_ms[i] : c_st7701s_panel.reset_delay_ms[i];
    }

    if (sg_override_cmds != NULL && sg_override_cmds_num > 0) {
        mipi.init_cmds     = sg_override_cmds;
        mipi.init_cmds_num = sg_override_cmds_num;
    } else {
        mipi.init_cmds     = c_st7701s_panel.init_cmds;
        mipi.init_cmds_num = c_st7701s_panel.init_cmds_num;
    }

    return tdd_disp_mipi_device_register(name, &mipi);
}

#endif /* ENABLE_MIPI_DSI */
