/**
 * @file sensors.c
 * @brief StackChan motion, light and clock interfaces.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */

#include "stackchan_internal.h"
#include "bmi270.h"
#include "tal_mutex.h"

// SI12T occupies 0x68. Never try the Bosch default address on StackChan.
#define BMI 0x69
#define BMM 0x10
#define LTR 0x23
static struct bmi2_dev imu;
static bool            initialized;

// Protect the Bosch context and each complete auxiliary-bus operation.
// The I2C mutex only covers a single transfer. Always take this lock first.
static MUTEX_HANDLE motion_lock;
// The light sensor needs 600 ms to settle. Motion reads can run during that delay.
static MUTEX_HANDLE light_lock;

OPERATE_RET sc_sensors_init(void)
{
    if (!motion_lock) {
        CHECK(tal_mutex_create_init(&motion_lock));
    }
    return light_lock ? OPRT_OK : tal_mutex_create_init(&light_lock);
}

static OPERATE_RET lock_motion(void)
{
    return motion_lock ? tal_mutex_lock(motion_lock) : OPRT_RESOURCE_NOT_READY;
}

static int8_t read_bmi(uint8_t reg, uint8_t *data, uint32_t len, void *context)
{
    return sc_read(BMI, reg, data, len) == OPRT_OK ? BMI2_OK : BMI2_E_COM_FAIL;
}

static int8_t write_bmi(uint8_t reg, const uint8_t *data, uint32_t len, void *context)
{
    uint8_t msg[33] = {reg};
    if (len > sizeof(msg) - 1)
        return BMI2_E_COM_FAIL;
    memcpy(msg + 1, data, len);
    return sc_send(BMI, msg, len + 1) == OPRT_OK ? BMI2_OK : BMI2_E_COM_FAIL;
}

static void delay_bmi(uint32_t us, void *context)
{
    tal_system_sleep((us + 999) / 1000 + 10);
}

static OPERATE_RET imu_init_locked(void)
{
    if (initialized)
        return OPRT_OK;
    imu = (struct bmi2_dev){
        .intf           = BMI2_I2C_INTF,
        .intf_ptr       = &imu,
        .read           = read_bmi,
        .write          = write_bmi,
        .delay_us       = delay_bmi,
        .read_write_len = 32,
    };
    uint8_t sensors[] = {BMI2_ACCEL, BMI2_GYRO};
    if (bmi270_init(&imu) != BMI2_OK || bmi270_sensor_enable(sensors, 2, &imu) != BMI2_OK)
        return OPRT_COM_ERROR;
    // The enable command completes before the first accelerometer and gyro samples.
    const uint8_t ready = BMI2_DRDY_ACC | BMI2_DRDY_GYR;
    for (int attempt = 0; attempt < 20; ++attempt) {
        uint8_t status;
        if (bmi2_get_status(&status, &imu) != BMI2_OK) {
            return OPRT_COM_ERROR;
        }
        if ((status & ready) == ready) {
            initialized = true;
            return OPRT_OK;
        }
        tal_system_sleep(10);
    }
    return OPRT_TIMEOUT;
}

OPERATE_RET stackchan_imu_init(void)
{
    CHECK(lock_motion());
    OPERATE_RET rc = imu_init_locked();
    tal_mutex_unlock(motion_lock);
    return rc;
}

OPERATE_RET stackchan_imu_read(int16_t accel[3], int16_t gyro[3])
{
    if (!accel || !gyro)
        return OPRT_INVALID_PARM;
    struct bmi2_sens_data sample = {0};
    CHECK(lock_motion());
    bool valid = initialized && bmi2_get_sensor_data(&sample, &imu) == BMI2_OK;
    tal_mutex_unlock(motion_lock);
    if (!valid)
        return OPRT_COM_ERROR;
    accel[0] = sample.acc.x;
    accel[1] = sample.acc.y;
    accel[2] = sample.acc.z;
    gyro[0]  = sample.gyr.x;
    gyro[1]  = sample.gyr.y;
    gyro[2]  = sample.gyr.z;
    return OPRT_OK;
}

// BMM150 is wired to the BMI270 auxiliary master, not the host I2C bus.
static OPERATE_RET aux_wait(void)
{
    for (int n = 0; n < 10; ++n) {
        uint8_t status;
        tal_system_sleep(10);
        CHECK(sc_read(BMI, 3, &status, 1));
        if (!(status & 4))
            return OPRT_OK;
    }
    return OPRT_COM_ERROR;
}

static OPERATE_RET aux_write(uint8_t reg, uint8_t value)
{
    CHECK(sc_write(BMI, 0x4f, value));
    CHECK(sc_write(BMI, 0x4e, reg));
    return aux_wait();
}

static OPERATE_RET mag_read_locked(int16_t xyz[3])
{
    static bool enabled;
    uint8_t     data[6];
    if (!xyz)
        return OPRT_INVALID_PARM;
    CHECK(imu_init_locked());
    if (!enabled) {
        if (bmi2_set_adv_power_save(BMI2_DISABLE, &imu) != BMI2_OK)
            return OPRT_COM_ERROR;
        CHECK(sc_update(BMI, 0x6b, 0x20, 0x20));
        CHECK(sc_update(BMI, 0x7d, 1, 0));
        CHECK(sc_write(BMI, 0x4c, 0x80));
        CHECK(sc_write(BMI, 0x4b, BMM << 1));
        CHECK(aux_write(0x4b, 0x83));
        for (int i = 0; i < 2; ++i) {
            CHECK(sc_write(BMI, 0x4d, 0x40));
            CHECK(aux_wait());
            CHECK(sc_read(BMI, 4, data, 1));
        }
        if (data[0] != 0x32)
            return OPRT_COM_ERROR;
        CHECK(aux_write(0x4c, 0x38));
        CHECK(sc_write(BMI, 0x4c, 0x4f));
        CHECK(sc_write(BMI, 0x4d, 0x42));
        CHECK(sc_update(BMI, 0x7d, 1, 1));
        tal_system_sleep(100);
        enabled = true;
    }
    CHECK(sc_read(BMI, 4, data, sizeof(data)));
    for (int i = 0; i < 3; ++i)
        xyz[i] = (int16_t)(data[2 * i] | (data[2 * i + 1] << 8)) >> (i == 2 ? 1 : 3);
    return OPRT_OK;
}

OPERATE_RET stackchan_mag_read(int16_t xyz[3])
{
    CHECK(lock_motion());
    OPERATE_RET rc = mag_read_locked(xyz);
    tal_mutex_unlock(motion_lock);
    return rc;
}

static OPERATE_RET light_read_locked(uint16_t *visible_ir, uint16_t *ir, uint16_t *proximity)
{
    static bool enabled;
    uint8_t     data[7];
    if (!visible_ir || !ir || !proximity)
        return OPRT_INVALID_PARM;
    if (!enabled) {
        // ESP32 TKL probes with a zero-length send. NACK and timeout share one error code.
        CHECK(sc_send(LTR, NULL, 0));
        CHECK(sc_write(LTR, 0x80, 1));
        CHECK(sc_write(LTR, 0x81, 3));
        tal_system_sleep(600);
        enabled = true;
    }
    OPERATE_RET rc = sc_read(LTR, 0x88, data, sizeof(data));
    if (rc != OPRT_OK) {
        enabled = false;
        return rc;
    }
    *ir         = data[0] | (data[1] << 8);
    *visible_ir = data[2] | (data[3] << 8);
    *proximity  = data[5] | ((data[6] & 7) << 8);
    return OPRT_OK;
}

OPERATE_RET stackchan_light_read(uint16_t *visible_ir, uint16_t *ir, uint16_t *proximity)
{
    if (!light_lock) {
        return OPRT_RESOURCE_NOT_READY;
    }
    CHECK(tal_mutex_lock(light_lock));
    OPERATE_RET rc = light_read_locked(visible_ir, ir, proximity);
    tal_mutex_unlock(light_lock);
    return rc;
}

OPERATE_RET stackchan_clock_read(uint8_t *hours, uint8_t *minutes, uint8_t *seconds)
{
    uint8_t bcd[3];
    if (!hours || !minutes || !seconds)
        return OPRT_INVALID_PARM;
    CHECK(sc_read(0x51, 2, bcd, 3));
    if (bcd[0] & 0x80)
        return OPRT_COM_ERROR; // RTC voltage low
    for (int i = 0; i < 3; ++i) {
        if ((bcd[i] & 15) > 9)
            return OPRT_COM_ERROR;
        bcd[i] = (bcd[i] >> 4) * 10 + (bcd[i] & 15);
        if (bcd[i] >= (i == 2 ? 24 : 60))
            return OPRT_COM_ERROR;
    }
    *seconds = bcd[0];
    *minutes = bcd[1];
    *hours   = bcd[2];
    return OPRT_OK;
}

OPERATE_RET stackchan_clock_set(uint8_t hours, uint8_t minutes, uint8_t seconds)
{
    if (hours > 23 || minutes > 59 || seconds > 59)
        return OPRT_INVALID_PARM;
    uint8_t data[] = {2, seconds, minutes, hours};
    for (int i = 1; i <= 3; ++i)
        data[i] = (data[i] / 10) * 16 + data[i] % 10;
    return sc_send(0x51, data, sizeof(data));
}
