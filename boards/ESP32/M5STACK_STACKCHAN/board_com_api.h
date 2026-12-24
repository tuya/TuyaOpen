#pragma once
#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define STACKCHAN_LEDS 12
#define STACKCHAN_IR_TX 5
#define STACKCHAN_IR_RX 10
#define STACKCHAN_SD_CS 4
typedef enum { STACKCHAN_YAW = 1, STACKCHAN_PITCH = 2 } stackchan_axis_t;

OPERATE_RET board_register_hardware(void);
/* Standalone diagnostic only, before the network stack is started. */
OPERATE_RET stackchan_wifi_probe(uint16_t *count);
OPERATE_RET stackchan_clock_seconds_raw(uint8_t *seconds);
OPERATE_RET stackchan_sd_mount(void);
OPERATE_RET stackchan_sd_unmount(void);
typedef struct { uint16_t mark_us, space_us; } stackchan_pulse_t;
OPERATE_RET stackchan_ir_send(const stackchan_pulse_t *pulses, size_t count);
OPERATE_RET stackchan_ir_receive(stackchan_pulse_t *pulses, size_t *count, uint32_t timeout_ms);
OPERATE_RET stackchan_nfc_read(uint8_t reg, uint8_t *value);
OPERATE_RET stackchan_nfc_write(uint8_t reg, uint8_t value);
OPERATE_RET stackchan_imu_init(void);
OPERATE_RET stackchan_imu_read(int16_t accel[3], int16_t gyro[3]);
OPERATE_RET stackchan_mag_read(int16_t xyz[3]);
OPERATE_RET stackchan_light_read(uint16_t *visible_ir, uint16_t *ir, uint16_t *proximity);
OPERATE_RET stackchan_clock_set(uint8_t hours, uint8_t minutes, uint8_t seconds);
OPERATE_RET stackchan_clock_read(uint8_t *hours, uint8_t *minutes, uint8_t *seconds);
OPERATE_RET stackchan_backlight(uint8_t percent);
OPERATE_RET stackchan_battery(uint8_t *percent);
OPERATE_RET stackchan_bus_mv(uint16_t *mv);
OPERATE_RET stackchan_touch(uint8_t zones[3]);
OPERATE_RET stackchan_rgb(const uint16_t pixels[STACKCHAN_LEDS]);
OPERATE_RET stackchan_servo_power(bool on);
OPERATE_RET stackchan_servo_position(stackchan_axis_t axis, uint16_t *raw);
OPERATE_RET stackchan_move(stackchan_axis_t axis, int degrees, uint16_t zero, uint16_t duration_ms);
#ifdef __cplusplus
}
#endif
