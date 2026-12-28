/**
 * @file stackchan_base.c
 * @brief CoreS3 power, I2C, touch and StackChan base initialization.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */

#include "stackchan_internal.h"
#include "tkl_i2c.h"
#include "tkl_pinmux.h"
#include "tal_mutex.h"
#include "esp_rom_sys.h"

static MUTEX_HANDLE bus;

OPERATE_RET sc_send(uint8_t dev, const uint8_t *data, size_t n)
{
    if (!bus)
        return OPRT_COM_ERROR;
    CHECK(tal_mutex_lock(bus));
    OPERATE_RET rc = tkl_i2c_master_send(TUYA_I2C_NUM_0, dev, data, n, FALSE);
    tal_mutex_unlock(bus);
    return rc;
}

OPERATE_RET sc_write(uint8_t dev, uint8_t reg, uint8_t value)
{
    const uint8_t data[] = {reg, value};
    return sc_send(dev, data, sizeof(data));
}

static OPERATE_RET read_locked(uint8_t dev, uint8_t reg, uint8_t *data, size_t n)
{
    CHECK(tkl_i2c_master_send(TUYA_I2C_NUM_0, dev, &reg, 1, TRUE));
    return tkl_i2c_master_receive(TUYA_I2C_NUM_0, dev, data, n, FALSE);
}

OPERATE_RET sc_read(uint8_t dev, uint8_t reg, uint8_t *data, size_t n)
{
    if (!bus)
        return OPRT_COM_ERROR;
    CHECK(tal_mutex_lock(bus));
    OPERATE_RET rc = read_locked(dev, reg, data, n);
    tal_mutex_unlock(bus);
    return rc;
}

OPERATE_RET sc_update(uint8_t dev, uint8_t reg, uint8_t mask, uint8_t value)
{
    if (!bus)
        return OPRT_COM_ERROR;
    CHECK(tal_mutex_lock(bus));
    uint8_t     old;
    OPERATE_RET rc = read_locked(dev, reg, &old, 1);
    if (rc == OPRT_OK) {
        uint8_t data[] = {reg, (old & ~mask) | (value & mask)};
        rc             = tkl_i2c_master_send(TUYA_I2C_NUM_0, dev, data, 2, FALSE);
    }
    tal_mutex_unlock(bus);
    return rc;
}

OPERATE_RET stackchan_battery(uint8_t *percent)
{
    uint8_t value;
    if (!percent)
        return OPRT_INVALID_PARM;
    CHECK(sc_read(AXP, 0xa4, &value, 1));
    if (value > 100)
        return OPRT_COM_ERROR;
    *percent = value;
    return OPRT_OK;
}

OPERATE_RET stackchan_backlight(uint8_t percent)
{
    if (percent > 100)
        return OPRT_INVALID_PARM;
    if (percent)
        CHECK(sc_write(AXP, 0x99, 20 + percent * 8 / 100));
    return sc_update(AXP, 0x90, 0x80, percent ? 0x80 : 0);
}

OPERATE_RET stackchan_bus_mv(uint16_t *mv)
{
    uint8_t data[2];
    if (!mv)
        return OPRT_INVALID_PARM;
    CHECK(sc_read(0x41, 2, data, 2));
    *mv = ((data[0] & 127) * 256 + data[1]) * 5 / 4;
    return OPRT_OK;
}

OPERATE_RET stackchan_touch(uint8_t zones[3])
{
    uint8_t v;
    if (!zones)
        return OPRT_INVALID_PARM;
    CHECK(sc_read(SI12T, 0x10, &v, 1));
    for (int i = 0; i < 3; ++i)
        zones[i] = (v >> (4 - 2 * i)) & 3;
    return OPRT_OK;
}

OPERATE_RET stackchan_rgb(const uint16_t pixels[STACKCHAN_LEDS])
{
    if (!pixels)
        return OPRT_INVALID_PARM;
    uint8_t data[1 + 2 * STACKCHAN_LEDS] = {0x30};
    for (int i = 0; i < STACKCHAN_LEDS; ++i) {
        data[2 * i + 1] = pixels[i] & 255;
        data[2 * i + 2] = pixels[i] >> 8;
    }
    CHECK(sc_send(PY32, data, sizeof(data)));
    return sc_write(PY32, 0x24, 0x40 | STACKCHAN_LEDS);
}

static OPERATE_RET init_base(void)
{
    uint8_t version = 0;
    for (int i = 0; i < 6; ++i) {
        tal_system_sleep(200);
        if (sc_read(PY32, 2, &version, 1) == OPRT_OK && version && version != 255)
            break;
        version = 0;
    }
    if (!version)
        return OPRT_COM_ERROR;
    // VM_EN low before setting direction. Never move on boot.
    CHECK(sc_update(PY32, 5, 1, 0));
    CHECK(sc_update(PY32, 3, 1, 1));
    CHECK(sc_update(PY32, 0x0b, 1, 0));
    CHECK(sc_update(PY32, 0x09, 1, 1));
    CHECK(sc_update(PY32, 4, 0x20, 0x20));
    CHECK(sc_update(PY32, 0x0c, 0x20, 0));
    CHECK(sc_update(PY32, 0x0a, 0x20, 0x20));
    CHECK(sc_update(PY32, 0x14, 0x20, 0));
    CHECK(sc_write(PY32, 0x24, STACKCHAN_LEDS));
    tal_system_sleep(200);
    const uint16_t dark[STACKCHAN_LEDS] = {0};
    CHECK(stackchan_rgb(dark));
    for (int reg = 10; reg <= 15; ++reg)
        CHECK(sc_write(SI12T, reg, 0));
    CHECK(sc_write(SI12T, 9, 7));
    CHECK(sc_write(SI12T, 8, 0x22));
    for (int reg = 2; reg <= 6; ++reg)
        CHECK(sc_write(SI12T, reg, 0x33));
    return sc_servo_init();
}

// Limit inrush on the CoreS3 BUS_OUT rail before probing the base.
static OPERATE_RET sc_base_power(void)
{
    uint8_t state;
    CHECK(sc_read(AW, 2, &state, 1));
    if (state & 2)
        return OPRT_OK;
    for (int i = 0; i < 8; ++i) {
        if (sc_write(AW, 2, state | 2) != OPRT_OK)
            goto fail;
        esp_rom_delay_us(i * 16);
        if (sc_write(AW, 2, state) != OPRT_OK)
            goto fail;
        esp_rom_delay_us(1000);
    }
    uint8_t actual;
    if (sc_write(AW, 2, state | 2) == OPRT_OK && sc_read(AW, 2, &actual, 1) == OPRT_OK && actual == (state | 2))
        return OPRT_OK;
fail:
    for (int i = 0; i < 3; ++i) {
        if (sc_write(AW, 2, state) == OPRT_OK && sc_read(AW, 2, &actual, 1) == OPRT_OK && !(actual & 2))
            break;
    }
    return OPRT_COM_ERROR;
}

OPERATE_RET stackchan_base_init(void)
{
    if (!bus)
        CHECK(tal_mutex_create_init(&bus));
    const TUYA_IIC_BASE_CFG_T cfg = {.speed = TUYA_IIC_BUS_SPEED_100K, .addr_width = TUYA_IIC_ADDRESS_7BIT};
    CHECK(tkl_io_pinmux_config(12, TUYA_IIC0_SDA));
    CHECK(tkl_io_pinmux_config(11, TUYA_IIC0_SCL));
    CHECK(tkl_i2c_init(TUYA_I2C_NUM_0, &cfg));
    uint8_t id;
    CHECK(sc_read(AW, 0x10, &id, 1));
    if (id != 0x23)
        return OPRT_COM_ERROR;
    CHECK(sc_read(AXP, 3, &id, 1));
    if ((id & 0xcf) != 0x4a)
        return OPRT_COM_ERROR;
    // ALDO1 1.8 V, ALDO2/3/4 3.3 V. Preserve charger configuration.
    for (int i = 0; i < 4; ++i)
        CHECK(sc_write(AXP, 0x92 + i, i ? 28 : 13));
    CHECK(sc_update(AXP, 0x90, 0x0f, 0x0f));
    CHECK(sc_write(AW, 0x11, 0x10));
    CHECK(sc_write(AW, 0x12, 0xff));
    CHECK(sc_write(AW, 0x13, 0xff));
    CHECK(sc_update(AW, 2, 5, 1)); // Release touch, keep amplifier off.
    CHECK(sc_update(AW, 3, 0x83, 0x81));
    CHECK(sc_write(AW, 4, 0x18));
    CHECK(sc_write(AW, 5, 0x0c));
    tal_system_sleep(20);
    CHECK(sc_update(AW, 3, 2, 2)); // LCD reset release
    tal_system_sleep(100);
    CHECK(sc_base_power());
    CHECK(init_base());
    CHECK(sc_sensors_init());
    return sc_nfc_init();
}
