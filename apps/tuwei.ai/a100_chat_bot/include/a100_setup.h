/**
 * @file a100_setup.h
 * @brief A100 a100 setup.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
#pragma once
#include <stdbool.h>
#include "guided_wechat_state.h"

static inline bool a100_setup_complete(const guided_wechat_device_state_t *state)
{
    return state->auth_source != GUIDED_WECHAT_AUTH_NONE && state->activated && state->link_up && state->cloud_online &&
           state->pairing_state == GUIDED_WECHAT_PAIRING_IDLE;
}

bool a100_controls_enabled(void);
void a100_setup_unlock(void);
void a100_setup_reset(void);
