/**
 * @file desk_buddy_chat.h
 * @brief Desk Buddy application-owned chat entry.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef DESK_BUDDY_CHAT_H
#define DESK_BUDDY_CHAT_H

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

OPERATE_RET desk_buddy_chat_init(void);
OPERATE_RET desk_buddy_chat_set_volume(int volume);
int desk_buddy_chat_get_volume(void);

#ifdef __cplusplus
}
#endif

#endif /* DESK_BUDDY_CHAT_H */
