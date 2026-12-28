/**
 * @file nfc.c
 * @brief ST25R3916 register access on the shared I2C bus.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */

#include "stackchan_internal.h"
#include "driver/i2c_master.h"

// ST25R3916 requires a repeated START. The ESP32 TKL splits send and receive
// into two transactions, so use the shared bus with an atomic IDF transfer.
static i2c_master_dev_handle_t nfc;

OPERATE_RET sc_nfc_init(void)
{
    if (nfc)
        return OPRT_OK;
    i2c_master_bus_handle_t   bus;
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = 0x50,
        .scl_speed_hz    = 100000,
    };
    if (i2c_master_get_bus_handle(0, &bus) || i2c_master_bus_add_device(bus, &cfg, &nfc))
        return OPRT_COM_ERROR;
    return OPRT_OK;
}

OPERATE_RET stackchan_nfc_read(uint8_t reg, uint8_t *value)
{
    if (!value || reg > 0x3f)
        return OPRT_INVALID_PARM;
    if (!nfc)
        return OPRT_COM_ERROR;
    uint8_t cmd = 0x40 | reg;
    return i2c_master_transmit_receive(nfc, &cmd, 1, value, 1, 100) ? OPRT_COM_ERROR : OPRT_OK;
}

OPERATE_RET stackchan_nfc_write(uint8_t reg, uint8_t value)
{
    if (reg >= 0x3f)
        return OPRT_INVALID_PARM;
    if (!nfc)
        return OPRT_COM_ERROR;
    uint8_t bytes[] = {reg, value};
    return i2c_master_transmit(nfc, bytes, 2, 100) ? OPRT_COM_ERROR : OPRT_OK;
}
