/**
 * @file tdd_tp_cst3240.c
 * @brief CST3240 capacitive touch controller driver implementation
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 *
 */

#include "tal_api.h"
#include "tkl_gpio.h"
#include "tkl_i2c.h"

#include "tdl_tp_driver.h"
#include "tdd_tp_cst3240.h"

/***********************************************************
************************macro define************************
***********************************************************/
#define CST3240_REG_1ST_PT     0xD000
#define CST3240_REG_CMD_INFO   0xD101
#define CST3240_REG_CMD_NORMAL 0xD109
#define CST3240_REG_IC_TYPE    0xD204

#define CST3240_PT_LEN         5
#define CST3240_STATUS_PRESS   0x06
#define CST3240_SYNC_BYTE      0xAB
#define CST3240_IC_TYPE_ID     0x3240

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef struct {
    TUYA_GPIO_NUM_E  rst_pin;
    TUYA_GPIO_NUM_E  intr_pin;
    TDD_TP_I2C_CFG_T i2c_cfg;
} TDD_TP_INFO_T;

/***********************************************************
***********************function define**********************
***********************************************************/
static void __cst3240_reset(TUYA_GPIO_NUM_E rst_pin)
{
    OPERATE_RET          rt = OPRT_OK;
    TUYA_GPIO_BASE_CFG_T gpio_cfg;

    if (rst_pin >= TUYA_GPIO_NUM_MAX) {
        return;
    }

    gpio_cfg.mode   = TUYA_GPIO_PUSH_PULL;
    gpio_cfg.direct = TUYA_GPIO_OUTPUT;
    gpio_cfg.level  = TUYA_GPIO_LEVEL_HIGH;
    TUYA_CALL_ERR_LOG(tkl_gpio_init(rst_pin, &gpio_cfg));

    tkl_gpio_write(rst_pin, TUYA_GPIO_LEVEL_LOW);
    tal_system_sleep(10);
    tkl_gpio_write(rst_pin, TUYA_GPIO_LEVEL_HIGH);
    tal_system_sleep(60);
}

static OPERATE_RET __cst3240_send_cmd(TUYA_I2C_NUM_E port, uint16_t cmd)
{
    uint8_t buf[2] = {(uint8_t)(cmd >> 8), (uint8_t)(cmd & 0xFF)};
    return tkl_i2c_master_send(port, CST3240_I2C_ADDR, buf, sizeof(buf), FALSE);
}

static OPERATE_RET __cst3240_stop_read(TUYA_I2C_NUM_E port)
{
    uint8_t sync = CST3240_SYNC_BYTE;
    return tdd_tp_i2c_port_write(port, CST3240_I2C_ADDR, CST3240_REG_1ST_PT, 2, &sync, 1);
}

static OPERATE_RET __cst3240_read_reg(TUYA_I2C_NUM_E port, uint16_t reg, uint8_t *buf, uint8_t len)
{
    OPERATE_RET rt;
    uint8_t     reg_buf[2] = {(uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF)};

    rt = tkl_i2c_master_send(port, CST3240_I2C_ADDR, reg_buf, sizeof(reg_buf), TRUE);
    if (rt != OPRT_OK) {
        return rt;
    }

    rt = tkl_i2c_master_receive(port, CST3240_I2C_ADDR, buf, len, FALSE);
    if (rt != OPRT_OK) {
        return rt;
    }

    (void)__cst3240_stop_read(port);
    return OPRT_OK;
}

static void __cst3240_probe_i2c_diag(TUYA_I2C_NUM_E port)
{
    uint8_t dummy = 0x00;
    PR_NOTICE("TP I2C scan on port %d ...", port);
    for (uint16_t addr = 0x08; addr < 0x78; addr++) {
        if (tkl_i2c_master_send(port, addr, &dummy, 1, FALSE) == OPRT_OK) {
            PR_NOTICE("TP I2C ACK at 7-bit 0x%02x", (unsigned)addr);
        }
    }
}

static OPERATE_RET __tdd_i2c_cst3240_open(TDD_TP_DEV_HANDLE_T device)
{
    OPERATE_RET    rt   = OPRT_OK;
    TDD_TP_INFO_T *info = (TDD_TP_INFO_T *)device;
    TUYA_IIC_BASE_CFG_T cfg;
    uint8_t        id_buf[4] = {0};

    TUYA_CHECK_NULL_RETURN(info, OPRT_INVALID_PARM);

    __cst3240_reset(info->rst_pin);

    if (info->intr_pin < TUYA_GPIO_NUM_MAX) {
        TUYA_GPIO_BASE_CFG_T gpio_cfg = {0};
        gpio_cfg.mode   = TUYA_GPIO_PULLUP;
        gpio_cfg.direct = TUYA_GPIO_INPUT;
        TUYA_CALL_ERR_LOG(tkl_gpio_init(info->intr_pin, &gpio_cfg));
    }

    tdd_tp_i2c_pinmux_config(&(info->i2c_cfg));

    memset(&cfg, 0, sizeof(cfg));
    cfg.role       = TUYA_IIC_MODE_MASTER;
    cfg.speed      = TUYA_IIC_BUS_SPEED_100K;
    cfg.addr_width = TUYA_IIC_ADDRESS_7BIT;
    TUYA_CALL_ERR_RETURN(tkl_i2c_init(info->i2c_cfg.port, &cfg));

    for (int i = 0; i < 3; i++) {
        rt = __cst3240_send_cmd(info->i2c_cfg.port, CST3240_REG_CMD_INFO);
    }
    if (rt != OPRT_OK) {
        PR_ERR("CST3240 info cmd failed: %d", rt);
        __cst3240_probe_i2c_diag(info->i2c_cfg.port);
        (void)tkl_i2c_deinit(info->i2c_cfg.port);
        return rt;
    }

    rt = __cst3240_read_reg(info->i2c_cfg.port, CST3240_REG_IC_TYPE, id_buf, sizeof(id_buf));
    (void)__cst3240_send_cmd(info->i2c_cfg.port, CST3240_REG_CMD_NORMAL);
    if (rt != OPRT_OK) {
        PR_ERR("CST3240 read ID failed: %d", rt);
        (void)tkl_i2c_deinit(info->i2c_cfg.port);
        return rt;
    }

    uint16_t chip_id = ((uint16_t)id_buf[3] << 8) | id_buf[2];
    PR_INFO("CST3240 chip_id=0x%04x (raw=%02x %02x %02x %02x)", chip_id, id_buf[0], id_buf[1], id_buf[2], id_buf[3]);
    if (chip_id != CST3240_IC_TYPE_ID) {
        PR_WARN("CST3240 unexpected chip_id=0x%04x", chip_id);
    }

    return OPRT_OK;
}

static OPERATE_RET __tdd_i2c_cst3240_read(TDD_TP_DEV_HANDLE_T device, uint8_t max_num, TDL_TP_POS_T *point,
                                          uint8_t *point_num)
{
    OPERATE_RET    rt   = OPRT_OK;
    TDD_TP_INFO_T *info = (TDD_TP_INFO_T *)device;
    uint8_t        buf[CST3240_PT_LEN] = {0};

    if (info == NULL || point == NULL || point_num == NULL || max_num == 0) {
        return OPRT_INVALID_PARM;
    }

    *point_num = 0;

    rt = __cst3240_read_reg(info->i2c_cfg.port, CST3240_REG_1ST_PT, buf, sizeof(buf));
    if (rt != OPRT_OK) {
        return rt;
    }

    if ((buf[0] & 0x0F) == CST3240_STATUS_PRESS) {
        point[0].x = ((uint16_t)buf[1] << 4) | ((buf[3] >> 4) & 0x0F);
        point[0].y = ((uint16_t)buf[2] << 4) | (buf[3] & 0x0F);
        *point_num = 1;
    }

    return OPRT_OK;
}

static OPERATE_RET __tdd_i2c_cst3240_close(TDD_TP_DEV_HANDLE_T device)
{
    TDD_TP_INFO_T *info = (TDD_TP_INFO_T *)device;

    if (info == NULL) {
        return OPRT_INVALID_PARM;
    }

    return tkl_i2c_deinit(info->i2c_cfg.port);
}

OPERATE_RET tdd_tp_i2c_cst3240_register(char *name, TDD_TP_CST3240_INFO_T *cfg)
{
    TDD_TP_INFO_T *tdd_info = NULL;
    TDD_TP_INTFS_T infs     = {0};

    TUYA_CHECK_NULL_RETURN(name, OPRT_INVALID_PARM);
    TUYA_CHECK_NULL_RETURN(cfg, OPRT_INVALID_PARM);

    tdd_info = (TDD_TP_INFO_T *)tal_malloc(sizeof(TDD_TP_INFO_T));
    if (NULL == tdd_info) {
        return OPRT_MALLOC_FAILED;
    }
    memset(tdd_info, 0, sizeof(TDD_TP_INFO_T));

    tdd_info->rst_pin  = cfg->rst_pin;
    tdd_info->intr_pin = cfg->intr_pin;
    memcpy(&tdd_info->i2c_cfg, &cfg->i2c_cfg, sizeof(TDD_TP_I2C_CFG_T));

    infs.open  = __tdd_i2c_cst3240_open;
    infs.read  = __tdd_i2c_cst3240_read;
    infs.close = __tdd_i2c_cst3240_close;

    OPERATE_RET rt = tdl_tp_device_register(name, (TDD_TP_DEV_HANDLE_T)tdd_info, &cfg->tp_cfg, &infs);
    if (rt != OPRT_OK) {
        tal_free(tdd_info);
    }
    return rt;
}
