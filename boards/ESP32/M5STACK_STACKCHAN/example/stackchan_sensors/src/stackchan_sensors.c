/**
 * @file stackchan_sensors.c
 * @brief Read StackChan sensors without enabling the servos.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */

#include "board_com_api.h"
#include "tal_api.h"
#include "tkl_output.h"

static void sensor_task(void *arg)
{
    tal_log_init(TAL_LOG_LEVEL_NOTICE, 1024, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    OPERATE_RET rc = board_register_hardware();
    if (rc != OPRT_OK) {
        PR_ERR("StackChan registration failed: %d", rc);
        return;
    }
    PR_NOTICE("StackChan sensors ready");
    uint8_t id;
    if (stackchan_nfc_read(0x3f, &id) == OPRT_OK) {
        PR_NOTICE("ST25R3916 identity 0x%02x", id);
    }
    rc = stackchan_imu_init();
    if (rc != OPRT_OK) {
        PR_ERR("BMI270 init failed: %d", rc);
    }

    bool light_available = true;
    bool clock_warned    = false;
    while (1) {
        uint8_t  battery, touch[3], h, m, sec;
        uint16_t mv, light, ir, proximity;
        int16_t  accel[3], gyro[3], mag[3];
        if (stackchan_battery(&battery) == OPRT_OK && stackchan_bus_mv(&mv) == OPRT_OK) {
            PR_NOTICE("Battery %u percent, bus %u mV", battery, mv);
        }
        if (stackchan_clock_read(&h, &m, &sec) == OPRT_OK) {
            PR_NOTICE("RTC %02u:%02u:%02u", h, m, sec);
        } else if (!clock_warned) {
            PR_WARN("RTC time unavailable");
            clock_warned = true;
        }
        if (light_available) {
            rc = stackchan_light_read(&light, &ir, &proximity);
            if (rc == OPRT_OK) {
                PR_NOTICE("Light %u IR %u proximity %u", light, ir, proximity);
            } else if (rc == OPRT_NOT_FOUND) {
                PR_WARN("LTR-553 not responding at 0x23, skipping light measurements");
                light_available = false;
            }
        }
        if (stackchan_imu_read(accel, gyro) == OPRT_OK) {
            PR_NOTICE("Accel %d %d %d gyro %d %d %d", accel[0], accel[1], accel[2], gyro[0], gyro[1], gyro[2]);
        }
        if (stackchan_mag_read(mag) == OPRT_OK) {
            PR_NOTICE("Mag %d %d %d", mag[0], mag[1], mag[2]);
        }
        if (stackchan_touch(touch) == OPRT_OK) {
            PR_NOTICE("Head %u %u %u", touch[0], touch[1], touch[2]);
        }
        tal_system_sleep(2000);
    }
}

void tuya_app_main(void)
{
    static THREAD_HANDLE thread;
    THREAD_CFG_T         cfg = {.stackDepth = 4096, .priority = THREAD_PRIO_1, .thrdname = "stackchan"};
    tal_thread_create_and_start(&thread, NULL, NULL, sensor_task, NULL, &cfg);
}
