/**
 * @file board_com_api.h
 * @brief Common board hardware registration for GD32H77EI DESK BUDDY.
 *
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __BOARD_COM_API_H__
#define __BOARD_COM_API_H__

#include "tuya_cloud_types.h"

#define BOARD_FLASH_LED_NAME   "flash_led"
#define BOARD_FLASH_LED_NAME_2 "flash_led_2"

#ifdef __cplusplus
extern "C" {
#endif

OPERATE_RET board_register_hardware(void);
OPERATE_RET board_power_start(void);

#ifdef __cplusplus
}
#endif

#endif /* __BOARD_COM_API_H__ */
