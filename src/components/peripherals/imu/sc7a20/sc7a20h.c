/**
 * @file sc7a20h.c
 * @brief SC7A20H reset, identification and coherent three-axis sampling.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
#include "sc7a20h.h"
#include "tal_api.h"

#define SC7A20H_RESET_REG 0x68
#define SC7A20H_RESET_CMD 0xA5
#define SC7A20H_AXES      0x07
#define SC7A20H_BDU_HR    0x88

static OPERATE_RET write_reg(const TDD_SC7A20_CFG_T *cfg, uint8_t reg, uint8_t value)
{
    uint8_t data[] = {reg, value};
    return tkl_i2c_master_send(cfg->i2c_port, cfg->i2c_addr, data, sizeof(data), TRUE);
}

OPERATE_RET tdd_sc7a20h_init(const TDD_SC7A20_CFG_T *cfg)
{
    if (!cfg || cfg->low_power || cfg->hpf_data) {
        return OPRT_INVALID_PARM;
    }
    TUYA_IIC_BASE_CFG_T bus = {
        .role = TUYA_IIC_MODE_MASTER, .speed = TUYA_IIC_BUS_SPEED_400K, .addr_width = TUYA_IIC_ADDRESS_7BIT};
    OPERATE_RET rt = tkl_i2c_init(cfg->i2c_port, &bus);
    if (rt != OPRT_OK) {
        return rt;
    }

    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        // A reset may complete before the write is acknowledged. Verify the ID instead.
        write_reg(cfg, SC7A20H_RESET_REG, SC7A20H_RESET_CMD);
        tal_system_sleep(20);
        uint8_t reg = SC7A20_REG_WHO_AM_I;
        uint8_t id  = 0;
        if (tkl_i2c_master_send(cfg->i2c_port, cfg->i2c_addr, &reg, 1, FALSE) != OPRT_OK ||
            tkl_i2c_master_receive(cfg->i2c_port, cfg->i2c_addr, &id, 1, TRUE) != OPRT_OK ||
            id != SC7A20_WHO_AM_I_VAL) {
            continue;
        }
        rt = write_reg(cfg, SC7A20_REG_CTRL_REG1, cfg->odr | SC7A20H_AXES);
        if (rt != OPRT_OK) {
            return rt;
        }
        return write_reg(cfg, SC7A20_REG_CTRL_REG4, (cfg->range << 4) | SC7A20H_BDU_HR);
    }
    return OPRT_COM_ERROR;
}
