/**
 * @file tdd_disp_mipi_jd9165t.c
 * @brief JD9165T MIPI-DSI panel driver (1024x600, 4 lanes, 60 Hz).
 *
 * Panel data only: timing, default reset delays and the DCS init sequence.
 * Board wiring arrives through TDD_DISP_MIPI_BOARD_IO_T; link bring-up and
 * frame submission stay in the shared MIPI bus driver.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"

#if defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)

#include "tdd_disp_mipi_jd9165t.h"

/***********************************************************
************************macro define************************
***********************************************************/
#define JD9165T_WIDTH  1024U
#define JD9165T_HEIGHT 600U
#define JD9165T_LANES  4U
#define JD9165T_FPS    60U

#define JD9165T_HSYNC_PULSE 2U
#define JD9165T_HSYNC_BACK  100U
#define JD9165T_HSYNC_FRONT 100U
#define JD9165T_VSYNC_PULSE 2U
#define JD9165T_VSYNC_BACK  12U
#define JD9165T_VSYNC_FRONT 95U

/***********************************************************
***********************variable define**********************
***********************************************************/
static const uint8_t c_cmd_df[]    = {0x90, 0x85, 0x15};
static const uint8_t c_cmd_de_00[] = {0x00};
static const uint8_t c_cmd_de_02[] = {0x02};
static const uint8_t c_cmd_de_04[] = {0x04};

static const uint8_t c_cmd_b6[] = {0x11, 0x4F, 0x00, 0x5F, 0x0D, 0x16, 0xC0, 0xEE, 0x00, 0x5F, 0x0D, 0x8F};
static const uint8_t c_cmd_b7[] = {0x00, 0x9C, 0x9C};
static const uint8_t c_cmd_bb[] = {0x06, 0x54, 0x2C};
static const uint8_t c_cmd_c1[] = {0x40, 0x01, 0x00};
static const uint8_t c_cmd_c3[] = {0x0C, 0x01, 0x00, 0x0C, 0x18, 0xFF, 0x78, 0x12, 0xE8};
static const uint8_t c_cmd_c4[] = {0x13, 0x2C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x22};
static const uint8_t c_cmd_c8[] = {0x6E, 0x60, 0x57, 0x46, 0x39, 0x36, 0x27, 0x2B, 0x15, 0x2E, 0x2C, 0x2C, 0x49, 0x38,
                                   0x42, 0x36, 0x36, 0x2F, 0x2A, 0x28, 0x27, 0x6E, 0x60, 0x57, 0x46, 0x39, 0x36, 0x27,
                                   0x2B, 0x15, 0x2E, 0x2C, 0x2C, 0x49, 0x38, 0x42, 0x36, 0x36, 0x2F, 0x2A, 0x28, 0x27};
static const uint8_t c_cmd_cb[] = {0x71, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x30};
static const uint8_t c_cmd_ce[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                   0xFF, 0xFF, 0xFF, 0xFC, 0xFF, 0xFF, 0xFF, 0xFC, 0x02};
static const uint8_t c_cmd_cf[] = {0x00, 0x02, 0x00, 0x02, 0x02, 0x02, 0x7C, 0x03,
                                   0x7C, 0x00, 0x00, 0x05, 0x7C, 0x05, 0x7C};
static const uint8_t c_cmd_d0_gip[] = {0x00, 0xDF, 0xDF, 0xDF, 0xDF, 0xDF, 0xDF, 0xDF, 0xD2, 0xD0, 0xDF, 0xDF,
                                       0xDD, 0xC2, 0xC0, 0xDB, 0xD9, 0xCE, 0xCC, 0xCA, 0xC8, 0xC6, 0xC4};
static const uint8_t c_cmd_d1_gip[] = {0x00, 0xDF, 0xDF, 0xDF, 0xDF, 0xDF, 0xDF, 0xDF, 0xD3, 0xD1, 0xDF, 0xDF,
                                       0xDD, 0xC3, 0xC1, 0xDC, 0xDA, 0xCF, 0xCD, 0xCB, 0xC9, 0xC7, 0xC5};
static const uint8_t c_cmd_d2_gip[] = {0x00, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x13, 0x11, 0x1F, 0x1D,
                                       0x1F, 0x01, 0x03, 0x05, 0x07, 0x09, 0x0B, 0x0D, 0x0F, 0x1A, 0x1C};
static const uint8_t c_cmd_d3_gip[] = {0x00, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x12, 0x10, 0x1F, 0x1D,
                                       0x1F, 0x00, 0x02, 0x04, 0x06, 0x08, 0x0A, 0x0C, 0x0E, 0x19, 0x1B};
static const uint8_t c_cmd_d4[]     = {0x30, 0x00, 0x00, 0x0A, 0x00, 0x0C, 0x00, 0x04, 0xBA, 0x04, 0xBA,
                                       0x08, 0x08, 0x00, 0x00, 0x80, 0x01, 0xC0, 0x01, 0x00, 0x04, 0xBB,
                                       0x04, 0xBB, 0x00, 0x00, 0x08, 0x08, 0x11, 0x84, 0xCC, 0xC0, 0x05,
                                       0x03, 0x01, 0x00, 0x12, 0x04, 0x0A, 0x04, 0xCA, 0x00, 0x0F};
static const uint8_t c_cmd_d5[]     = {0x02, 0x14, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF7, 0x00, 0x0E,
                                       0x10, 0xF7, 0x07, 0x04, 0x18, 0x1E, 0x3C, 0x00, 0x00, 0x01, 0x2F, 0x0F};
static const uint8_t c_cmd_d6[]     = {0x04, 0x02, 0x04, 0x02, 0x04, 0x04, 0x04, 0x04, 0x04, 0x02, 0x04, 0x04};
static const uint8_t c_cmd_c5[]     = {0x4A, 0x00};
static const uint8_t c_cmd_d0_goa[] = {0x00, 0x00, 0x11, 0x00, 0x11, 0x26, 0x4A, 0xEC, 0x10, 0x59, 0x8D, 0x26,
                                       0x4A, 0xEC, 0x10, 0x59, 0x8D, 0x00, 0x66, 0xDD, 0x66, 0xDD, 0xEA, 0x86,
                                       0x20, 0xDC, 0x95, 0x41, 0xEA, 0x86, 0x20, 0xDC, 0x95, 0x41};
static const uint8_t c_cmd_d6_goa[] = {0x01, 0x01, 0x00, 0x10, 0x00, 0x48, 0x00, 0x01};
static const uint8_t c_cmd_b0[]     = {0x31, 0x01};

static const TDD_DISP_MIPI_INIT_CMD_T c_jd9165t_init_cmds[] = {
    {0xDF, 0, c_cmd_df, sizeof(c_cmd_df)},
    {0x00, 1, NULL, 0},
    {0xDE, 0, c_cmd_de_00, sizeof(c_cmd_de_00)},
    {0x00, 1, NULL, 0},
    {0xB6, 0, c_cmd_b6, sizeof(c_cmd_b6)},
    {0x00, 1, NULL, 0},
    {0xB7, 0, c_cmd_b7, sizeof(c_cmd_b7)},
    {0x00, 1, NULL, 0},
    {0xBB, 0, c_cmd_bb, sizeof(c_cmd_bb)},
    {0x00, 1, NULL, 0},
    {0xC1, 0, c_cmd_c1, sizeof(c_cmd_c1)},
    {0x00, 1, NULL, 0},
    {0xC3, 0, c_cmd_c3, sizeof(c_cmd_c3)},
    {0x00, 1, NULL, 0},
    {0xC4, 0, c_cmd_c4, sizeof(c_cmd_c4)},
    {0x00, 1, NULL, 0},
    {0xC8, 0, c_cmd_c8, sizeof(c_cmd_c8)},
    {0x00, 1, NULL, 0},
    {0xCB, 0, c_cmd_cb, sizeof(c_cmd_cb)},
    {0x00, 1, NULL, 0},
    {0xCE, 0, c_cmd_ce, sizeof(c_cmd_ce)},
    {0x00, 1, NULL, 0},
    {0xCF, 0, c_cmd_cf, sizeof(c_cmd_cf)},
    {0x00, 1, NULL, 0},
    {0xD0, 0, c_cmd_d0_gip, sizeof(c_cmd_d0_gip)},
    {0x00, 1, NULL, 0},
    {0xD1, 0, c_cmd_d1_gip, sizeof(c_cmd_d1_gip)},
    {0x00, 1, NULL, 0},
    {0xD2, 0, c_cmd_d2_gip, sizeof(c_cmd_d2_gip)},
    {0x00, 1, NULL, 0},
    {0xD3, 0, c_cmd_d3_gip, sizeof(c_cmd_d3_gip)},
    {0x00, 1, NULL, 0},
    {0xD4, 0, c_cmd_d4, sizeof(c_cmd_d4)},
    {0x00, 1, NULL, 0},
    {0xD5, 0, c_cmd_d5, sizeof(c_cmd_d5)},
    {0x00, 1, NULL, 0},
    {0xD6, 0, c_cmd_d6, sizeof(c_cmd_d6)},
    {0x00, 1, NULL, 0},
    {0xDE, 0, c_cmd_de_02, sizeof(c_cmd_de_02)},
    {0x00, 1, NULL, 0},
    {0xC5, 0, c_cmd_c5, sizeof(c_cmd_c5)},
    {0x00, 1, NULL, 0},
    {0xD0, 0, c_cmd_d0_goa, sizeof(c_cmd_d0_goa)},
    {0x00, 1, NULL, 0},
    {0xD6, 0, c_cmd_d6_goa, sizeof(c_cmd_d6_goa)},
    {0x00, 1, NULL, 0},
    {0xDE, 0, c_cmd_de_04, sizeof(c_cmd_de_04)},
    {0x00, 1, NULL, 0},
    {0xB0, 0, c_cmd_b0, sizeof(c_cmd_b0)},
    {0x00, 1, NULL, 0},
    {0xDE, 0, c_cmd_de_00, sizeof(c_cmd_de_00)},
    {0x00, 1, NULL, 0},
    {0x11, 120, NULL, 0},
    {0x29, 0, NULL, 0},
};

static const TDD_DISP_MIPI_PANEL_T c_jd9165t_panel = {
    .width             = JD9165T_WIDTH,
    .height            = JD9165T_HEIGHT,
    .lanes             = JD9165T_LANES,
    .fps               = JD9165T_FPS,
    .pixel_fmt         = TUYA_PIXEL_FMT_RGB565,
    .hsync_pulse_width = JD9165T_HSYNC_PULSE,
    .hsync_back_porch  = JD9165T_HSYNC_BACK,
    .hsync_front_porch = JD9165T_HSYNC_FRONT,
    .vsync_pulse_width = JD9165T_VSYNC_PULSE,
    .vsync_back_porch  = JD9165T_VSYNC_BACK,
    .vsync_front_porch = JD9165T_VSYNC_FRONT,
    .reset_delay_ms    = {10, 50, 150},
    .init_cmds         = c_jd9165t_init_cmds,
    .init_cmds_num     = CNTSOF(c_jd9165t_init_cmds),
    .has_vram          = false,
};

static const TDD_DISP_MIPI_INIT_CMD_T *sg_override_cmds     = NULL;
static uint16_t                        sg_override_cmds_num = 0;

/***********************************************************
***********************function define**********************
***********************************************************/
OPERATE_RET tdd_disp_mipi_jd9165t_set_init_cmds(const TDD_DISP_MIPI_INIT_CMD_T *cmds, uint16_t num)
{
    if (cmds == NULL || num == 0) {
        return OPRT_INVALID_PARM;
    }

    sg_override_cmds     = cmds;
    sg_override_cmds_num = num;

    return OPRT_OK;
}

OPERATE_RET tdd_disp_mipi_jd9165t_register(char *name, const TDD_DISP_MIPI_BOARD_IO_T *io)
{
    return tdd_disp_mipi_panel_register(name, &c_jd9165t_panel, io, sg_override_cmds, sg_override_cmds_num);
}

#endif /* ENABLE_MIPI_DSI */
