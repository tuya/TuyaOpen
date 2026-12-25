/** @file tdl_camera_frame.h
 * @brief Owned camera frames. Pixel storage is deliberately opaque.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */
#ifndef TDL_CAMERA_FRAME_H
#define TDL_CAMERA_FRAME_H

#include "tuya_cloud_types.h"
#include "tuya_media_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tdl_camera_frame *TDL_CAMERA_FRAME_HANDLE_T;
typedef struct {
    TUYA_FRAME_FMT_E    fmt;
    TUYA_YUV422_ORDER_E yuv_order;
    uint16_t            width;
    uint16_t            height;
    uint32_t            stride;
    uint32_t            data_len;
    uint32_t            capacity;
    uint32_t            sequence;
} TDL_CAMERA_FRAME_INFO_T;

/* Owned frames require exclusive access; copying never transfers ownership.
 * A callback frame is borrowed and valid only until that callback returns.
 * Only owned frames may be released. All output buffers for read must be SRAM.
 */
OPERATE_RET tdl_camera_frame_create(uint32_t capacity, TDL_CAMERA_FRAME_HANDLE_T *out);
OPERATE_RET tdl_camera_frame_copy(TDL_CAMERA_FRAME_HANDLE_T dst, TDL_CAMERA_FRAME_HANDLE_T src);
OPERATE_RET tdl_camera_frame_get_info(TDL_CAMERA_FRAME_HANDLE_T frame, TDL_CAMERA_FRAME_INFO_T *info);
OPERATE_RET tdl_camera_frame_read(TDL_CAMERA_FRAME_HANDLE_T frame, uint32_t offset, void *sram_dst, uint32_t len);
/* Synchronous center crop. Destination must hold height * stride bytes.
 * No pointer to borrowed camera storage escapes this call. */
OPERATE_RET tdl_camera_frame_crop_rgb565(TDL_CAMERA_FRAME_HANDLE_T frame, uint16_t *dst, uint16_t width,
                                         uint16_t height, uint32_t stride);
OPERATE_RET tdl_camera_frame_release(TDL_CAMERA_FRAME_HANDLE_T frame);

#ifdef __cplusplus
}
#endif
#endif
