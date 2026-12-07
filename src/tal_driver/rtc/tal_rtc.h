/**
 * @file tal_rtc.h
 * @brief Tuya abstraction layer RTC API.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __TAL_RTC_H__
#define __TAL_RTC_H__

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

OPERATE_RET tal_rtc_init(void);
OPERATE_RET tal_rtc_deinit(void);
OPERATE_RET tal_rtc_time_set(TIME_T time_sec);
OPERATE_RET tal_rtc_time_get(TIME_T *time_sec);

#ifdef __cplusplus
}
#endif

#endif /* __TAL_RTC_H__ */
