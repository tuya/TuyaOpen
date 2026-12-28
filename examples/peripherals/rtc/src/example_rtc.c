/**
 * @file example_rtc.c
 * @brief Read UTC time and optionally verify a test write through TAL RTC.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_api.h"
#include "tal_rtc.h"
#include "tkl_output.h"

static void print_rtc_time(TIME_T timestamp)
{
    POSIX_TM_S tm;

    if (tal_time_gmtime_r(&timestamp, &tm) == NULL) {
        PR_ERR("RTC UTC conversion failed: %u", (unsigned)timestamp);
        return;
    }

    PR_NOTICE("RTC UTC: %04d-%02d-%02d %02d:%02d:%02d (%u)",
              tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
              tm.tm_hour, tm.tm_min, tm.tm_sec, (unsigned)timestamp);
}

void user_main(void)
{
    OPERATE_RET rt;

    tal_log_init(TAL_LOG_LEVEL_DEBUG, 1024, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    tal_time_service_init();

    PR_NOTICE("Application information:");
    PR_NOTICE("Project name:        %s", PROJECT_NAME);
    PR_NOTICE("App version:         %s", PROJECT_VERSION);
    PR_NOTICE("Compile time:        %s", __DATE__);
    PR_NOTICE("TuyaOpen version:    %s", OPEN_VERSION);
    PR_NOTICE("Platform chip:       %s", PLATFORM_CHIP);
    PR_NOTICE("Platform board:      %s", PLATFORM_BOARD);

    rt = tal_rtc_init();
    if (rt != OPRT_OK) {
        PR_ERR("tal_rtc_init failed: %d", rt);
        return;
    }

    TIME_T timestamp = 0;
#if defined(EXAMPLE_RTC_WRITE_TEST) && (EXAMPLE_RTC_WRITE_TEST == 1)
    const TIME_T expected = EXAMPLE_RTC_TEST_TIME;
    rt = tal_rtc_time_set(expected);
    if (rt != OPRT_OK) {
        PR_ERR("RTC test write failed: %d", rt);
    } else {
        rt = tal_rtc_time_get(&timestamp);
        if (rt != OPRT_OK) {
            PR_ERR("RTC read-back failed: %d", rt);
        } else if (timestamp == expected || timestamp == expected + 1U) {
            PR_NOTICE("RTC write verified: %u", (unsigned)timestamp);
        } else {
            PR_ERR("RTC mismatch: expected %u or %u, got %u",
                   (unsigned)expected, (unsigned)expected + 1U, (unsigned)timestamp);
        }
    }
#endif

    for (;;) {
        rt = tal_rtc_time_get(&timestamp);
        if (rt == OPRT_OK) {
            print_rtc_time(timestamp);
        } else {
            PR_ERR("RTC read failed: %d", rt);
        }
        tal_system_sleep(EXAMPLE_RTC_READ_INTERVAL_MS);
    }
}

#if OPERATING_SYSTEM == SYSTEM_LINUX
void main(int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    user_main();
}
#else
static THREAD_HANDLE sg_app_thread;

static void __app_thread(void *arg)
{
    (void)arg;
    user_main();
    tal_thread_delete(sg_app_thread);
    sg_app_thread = NULL;
}

void tuya_app_main(void)
{
    THREAD_CFG_T thread_cfg = {
        .stackDepth = 4096,
        .priority = THREAD_PRIO_1,
        .thrdname = "rtc_app",
    };

    tal_thread_create_and_start(&sg_app_thread, NULL, NULL,
                                __app_thread, NULL, &thread_cfg);
}
#endif
