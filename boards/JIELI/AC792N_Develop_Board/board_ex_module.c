/**
 * @file board_ex_module.c
 * @brief Board-level extension modules (display) for AC792N_Develop_Board.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"
#include "board_ex_module.h"

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
static OPERATE_RET __board_register_display(void)
{
    TDD_DISP_MIPI_BOARD_IO_T io;

    memset(&io, 0, sizeof(io));
    io.reset.pin            = BOARD_LCD_RESET_PIN;
    io.reset.active_level   = BOARD_LCD_RESET_ACTIVE_LEVEL;
    io.power.pin            = BOARD_LCD_POWER_PIN;
    io.power.active_level   = TUYA_GPIO_LEVEL_LOW;
    io.bl.type              = TUYA_DISP_BL_TP_GPIO;
    io.bl.gpio.pin          = BOARD_LCD_BL_PIN;
    io.bl.gpio.active_level = BOARD_LCD_BL_ACTIVE_LEVEL;
    io.rotation             = TUYA_DISPLAY_ROTATION_0;
    io.is_swap              = false;
    io.input_decompress     = false;
    io.power_owned_by_tdd   = false;

    return tdd_disp_mipi_st7701s_register((char *)DISPLAY_NAME, &io);
}
#endif

OPERATE_RET board_register_ex_module(void)
{
    OPERATE_RET ret = OPRT_OK;

#if defined(ENABLE_DISPLAY) && (ENABLE_DISPLAY == 1) && defined(ENABLE_MIPI_DSI) && (ENABLE_MIPI_DSI == 1)
    ret = __board_register_display();
    if (ret != OPRT_OK) {
        return ret;
    }
#endif

    return ret;
}
