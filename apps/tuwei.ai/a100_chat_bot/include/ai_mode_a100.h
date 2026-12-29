/**
 * @file ai_mode_a100.h
 * @brief A100 ai mode a100.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
#pragma once
#include "tuya_cloud_types.h"
#if BOARD_CHOICE_TUWEI_T5AI_A100 && ENABLE_COMP_AI_MODE_WAKEUP && ENABLE_COMP_AI_MODE_FREE
#define A100_KEY_VOICE 1
OPERATE_RET a100_voice_register(void);

bool a100_voice_sending(void);
bool a100_voice_accept_reply(void);
#endif

void        a100_capture_enable(bool enable);
void        a100_capture_reset(void);
OPERATE_RET a100_capture_init(void);
void        a100_capture_poll(void);
