/**
 * @file tuya_iot_rtc.h
 * @brief Shared cloud-time to RTC synchronization entry points.
 *
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */
#ifndef TUYA_IOT_RTC_H
#define TUYA_IOT_RTC_H

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Synchronize a cloud-provided UTC timestamp to the system and RTC.
 *
 * @param timestamp UTC timestamp in seconds.
 * @param source Short source name used in logs, for example "matop" or "http".
 * @return OPRT_OK on success, otherwise an error code.
 */
OPERATE_RET tuya_iot_rtc_sync(TIME_T timestamp, const char *source);

#ifdef __cplusplus
}
#endif

#endif /* TUYA_IOT_RTC_H */
