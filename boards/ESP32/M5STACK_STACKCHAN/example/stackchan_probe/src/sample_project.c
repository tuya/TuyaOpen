#include "board_com_api.h"

/**
 * @file sample_project.c
 * @brief Simple demonstration of a basic project template for the Tuya SDK.
 *
 * This file contains the implementation of a basic project template
 * designed for Tuya IoT projects. It demonstrates the initialization of the
 * Tuya Abstract Layer (TAL) logging system, a simple loop to print debug
 * messages, and the use of a task thread for executing the main logic. The
 * program showcases fundamental concepts such as logging, task creation, and
 * conditional compilation based on the operating system. It serves as a
 * starting point for developers new to Tuya's IoT platform, illustrating how to
 * structure a simple application and utilize Tuya's SDK for basic operations.
 *
 * The code is structured to support different execution paths based on the
 * operating system, demonstrating the portability and flexibility of Tuya's IoT
 * SDK across various platforms.
 *
 * @note This example is designed for educational purposes and may need to be
 * adapted for production environments.
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 *
 */
#include "tal_api.h"
#include "tal_cli.h"
#include "tkl_output.h"

/**
 * @brief user_main
 *
 * @return int
 */
int user_main()
{
    tal_log_init(TAL_LOG_LEVEL_DEBUG, 1024, (TAL_LOG_OUTPUT_CB)tkl_log_output);

    PR_NOTICE("Application information:");
    PR_NOTICE("Project name:        %s", PROJECT_NAME);
    PR_NOTICE("App version:         %s", PROJECT_VERSION);
    PR_NOTICE("Compile time:        %s", __DATE__);
    PR_NOTICE("TuyaOpen version:    %s", OPEN_VERSION);
    PR_NOTICE("TuyaOpen commit-id:  %s", OPEN_COMMIT);
    PR_NOTICE("Platform chip:       %s", PLATFORM_CHIP);
    PR_NOTICE("Platform board:      %s", PLATFORM_BOARD);
    PR_NOTICE("Platform commit-id:  %s", PLATFORM_COMMIT);

    OPERATE_RET rc = board_register_hardware();
    PR_NOTICE("StackChan BSP rc=%d",rc);
    if (rc == OPRT_OK) {
        uint8_t percent, touch[3], h, m, sec;
        uint16_t mv, als, ir, prox;
        int16_t acc[3], gyro[3], mag[3];
        if (!stackchan_battery(&percent)) PR_NOTICE("Battery %u%%", percent);
        if (!stackchan_bus_mv(&mv)) PR_NOTICE("Bus %u mV", mv);
        if (!stackchan_clock_read(&h, &m, &sec)) PR_NOTICE("RTC %02u:%02u:%02u",h,m,sec);
        if (!stackchan_light_read(&als, &ir, &prox)) PR_NOTICE("Light %u IR %u proximity %u",als,ir,prox);
        if (!stackchan_mag_read(mag)) PR_NOTICE("Mag %d %d %d",mag[0],mag[1],mag[2]);
        if (!stackchan_imu_init() && !stackchan_imu_read(acc,gyro))
            PR_NOTICE("Accel %d %d %d gyro %d %d %d",acc[0],acc[1],acc[2],gyro[0],gyro[1],gyro[2]);
        while (1) {
            if (!stackchan_touch(touch)) PR_NOTICE("Head %u %u %u",touch[0],touch[1],touch[2]);
            tal_system_sleep(500);
        }
    }
    while (1) {
        tal_system_sleep(10);
    }
}

/**
 * @brief main
 *
 * @param argc
 * @param argv
 * @return void
 */
#if OPERATING_SYSTEM == SYSTEM_LINUX
void main(int argc, char *argv[])
{
    user_main();
}
#else

/* Tuya thread handle */
static THREAD_HANDLE ty_app_thread = NULL;

/**
 * @brief  task thread
 *
 * @param[in] arg:Parameters when creating a task
 * @return none
 */
static void tuya_app_thread(void *arg)
{
    user_main();

    tal_thread_delete(ty_app_thread);
    ty_app_thread = NULL;
}

void tuya_app_main(void)
{
    THREAD_CFG_T thrd_param;

    memset(&thrd_param, 0, sizeof(THREAD_CFG_T));
    thrd_param.stackDepth = 1024 * 4;
    thrd_param.priority = THREAD_PRIO_1;
    thrd_param.thrdname = "tuya_app_main";

    tal_thread_create_and_start(&ty_app_thread, NULL, NULL, tuya_app_thread, NULL, &thrd_param);
}
#endif