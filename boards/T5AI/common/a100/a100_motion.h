/**
 * @file a100_motion.h
 * @brief A100 SC7A20H motion sensor.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
#pragma once
#include "tuya_cloud_types.h"
/** Initialize the SC7A20H on I2C1. */
bool a100_motion_init(void);
/** Read signed X, Y and Z samples from the SC7A20H. */
bool a100_motion_read(int16_t axes[3]);
