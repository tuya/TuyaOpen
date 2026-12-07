/**
 * @file tal_rtc.c
 * @brief Tuya abstraction layer RTC API.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tal_rtc.h"
#include "tkl_rtc.h"

TUYA_WEAK_ATTRIBUTE OPERATE_RET tal_rtc_init(void)
{
    return tkl_rtc_init();
}

TUYA_WEAK_ATTRIBUTE OPERATE_RET tal_rtc_deinit(void)
{
    return tkl_rtc_deinit();
}

TUYA_WEAK_ATTRIBUTE OPERATE_RET tal_rtc_time_set(TIME_T time_sec)
{
    return tkl_rtc_time_set(time_sec);
}

TUYA_WEAK_ATTRIBUTE OPERATE_RET tal_rtc_time_get(TIME_T *time_sec)
{
    return tkl_rtc_time_get(time_sec);
}
