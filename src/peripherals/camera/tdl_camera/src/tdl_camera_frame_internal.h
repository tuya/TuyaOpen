/**
 * @file tdl_camera_frame_internal.h
 * @brief Private frame storage and encoder writer.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */
#ifndef TDL_CAMERA_FRAME_INTERNAL_H
#define TDL_CAMERA_FRAME_INTERNAL_H
#include "tdl_camera_frame.h"

struct tdl_camera_frame {
    TDL_CAMERA_FRAME_INFO_T info;
    uint8_t                *data;
    void                   *allocation;
    void (*free_data)(void *);
};

/* Internal writer for encoder output. Does not publish partial images. */
OPERATE_RET tdl_camera_frame_append(TDL_CAMERA_FRAME_HANDLE_T frame, const void *data, uint32_t len);
#endif
