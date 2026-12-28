/**
 * @file sc7a20h.h
 * @brief SC7A20H startup sequence for the SC7A20 accelerometer driver.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
#pragma once
#include "sc7a20.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Reset and configure high-resolution sampling with block data update. */
OPERATE_RET tdd_sc7a20h_init(const TDD_SC7A20_CFG_T *cfg);

#ifdef __cplusplus
}
#endif
