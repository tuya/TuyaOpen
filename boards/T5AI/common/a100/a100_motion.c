/**
 * @file a100_motion.c
 * @brief A100 SC7A20H motion sensor.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
#include "a100_motion.h"
#include "tal_api.h"
#include "tkl_i2c.h"
#include "tkl_pinmux.h"
static bool sensor_write(uint8_t reg, uint8_t value)
{
    uint8_t bytes[] = {reg, value};
    return tkl_i2c_master_send(TUYA_I2C_NUM_1, 0x19, bytes, 2, TRUE) >= 0;
}

static bool sensor_read(uint8_t reg, uint8_t *data, unsigned len)
{
    return tkl_i2c_master_send(TUYA_I2C_NUM_1, 0x19, &reg, 1, FALSE) >= 0 &&
           tkl_i2c_master_receive(TUYA_I2C_NUM_1, 0x19, data, len, TRUE) >= 0;
}

bool a100_motion_init(void)
{
    TUYA_IIC_BASE_CFG_T cfg = {
        .role = TUYA_IIC_MODE_MASTER, .speed = TUYA_IIC_BUS_SPEED_400K, .addr_width = TUYA_IIC_ADDRESS_7BIT};
    tkl_io_pinmux_config(TUYA_GPIO_NUM_42, TUYA_IIC1_SCL);
    tkl_io_pinmux_config(TUYA_GPIO_NUM_43, TUYA_IIC1_SDA);
    if (tkl_i2c_init(TUYA_I2C_NUM_1, &cfg) != OPRT_OK)
        return false;
    uint8_t id;
    for (unsigned i = 0; i < 3; ++i) {
        sensor_write(0x68, 0xa5);
        tal_system_sleep(20);
        if (sensor_read(0x0f, &id, 1) && id == 0x11)
            return sensor_write(0x20, 0x47) && sensor_write(0x23, 0x88);
    }
    return false;
}

bool a100_motion_read(int16_t axes[3])
{
    uint8_t data[6];
    if (!axes || !sensor_read(0xa8, data, sizeof(data)))
        return false;
    for (unsigned i = 0; i < 3; ++i) {
        axes[i] = (int16_t)(data[2 * i] | (data[2 * i + 1] << 8)) >> 6;
    }
    return true;
}
