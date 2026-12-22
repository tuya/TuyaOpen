#pragma once
#include "tuya_cloud_types.h"
#if BOARD_CHOICE_TUYA_T5AI_BOARD_JD9855 && ENABLE_COMP_AI_MODE_WAKEUP && ENABLE_COMP_AI_MODE_FREE
#define A100_KEY_VOICE 1
OPERATE_RET a100_voice_register(void);

bool a100_voice_sending(void);
bool a100_voice_accept_reply(void);
#endif
