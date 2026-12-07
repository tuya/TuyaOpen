/**
 * @file desk_buddy_mode.h
 * @brief Desk Buddy application-owned hold-to-talk mode.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef DESK_BUDDY_MODE_H
#define DESK_BUDDY_MODE_H

#include "ai_manage_mode.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DESK_BUDDY_CHAT_MODE ((AI_CHAT_MODE_E)AI_CHAT_MODE_CUSTOM_START)

OPERATE_RET desk_buddy_mode_register(void);

#ifdef __cplusplus
}
#endif

#endif /* DESK_BUDDY_MODE_H */
