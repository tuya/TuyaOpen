/**
 * @file board_com_api.h
 * @author Tuya Inc.
 * @brief Common board-level hardware registration API for the AC79 devkit.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __JIELI_BOARD_COM_API_H__
#define __JIELI_BOARD_COM_API_H__

#include "tuya_cloud_types.h"
#include "board_ex_module.h"

OPERATE_RET board_register_hardware(void);

#endif /* __JIELI_BOARD_COM_API_H__ */
