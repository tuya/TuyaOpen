/**
 * @file tdl_camera_frame.c
 * @brief Safe frame storage and bounded access.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */
#include "tdl_camera_frame_internal.h"
#include "tal_memory.h"
#include "tkl_memory.h"
#include <stdint.h>
#include <string.h>

OPERATE_RET tdl_camera_frame_create(uint32_t capacity, TDL_CAMERA_FRAME_HANDLE_T *out)
{
    struct tdl_camera_frame *frame;
    size_t                   size;
    if (out == NULL) {
        return OPRT_INVALID_PARM;
    }
    *out = NULL;
    if (capacity == 0U || capacity > UINT32_MAX - 63U) {
        return OPRT_INVALID_PARM;
    }
    frame = tal_malloc(sizeof(*frame));
    if (frame == NULL) {
        return OPRT_MALLOC_FAILED;
    }
    memset(frame, 0, sizeof(*frame));
    size = ((size_t)capacity + 31U) & ~(size_t)31U;
#if (defined(ENABLE_PSRAM) && ENABLE_PSRAM == 1) || (defined(ENABLE_EXT_RAM) && ENABLE_EXT_RAM == 1)
    frame->allocation = tkl_system_psram_malloc(size + 31U);
    frame->free_data  = tkl_system_psram_free;
#else
    frame->allocation = tal_malloc(size + 31U);
    frame->free_data  = tal_free;
#endif
    if (frame->allocation == NULL) {
        tal_free(frame);
        return OPRT_MALLOC_FAILED;
    }
    frame->data          = (uint8_t *)(((uintptr_t)frame->allocation + 31U) & ~(uintptr_t)31U);
    frame->info.capacity = capacity;
    *out                 = frame;
    return OPRT_OK;
}

OPERATE_RET tdl_camera_frame_read(TDL_CAMERA_FRAME_HANDLE_T frame, uint32_t offset, void *dst, uint32_t len)
{
    if (frame == NULL || offset > frame->info.data_len || len > frame->info.data_len - offset ||
        (dst == NULL && len != 0U)) {
        return OPRT_INVALID_PARM;
    }
    if (len == 0U) {
        return OPRT_OK;
    }
    return tkl_system_memcpy(dst, frame->data + offset, len) != NULL ? OPRT_OK : OPRT_COM_ERROR;
}

OPERATE_RET tdl_camera_frame_get_info(TDL_CAMERA_FRAME_HANDLE_T frame, TDL_CAMERA_FRAME_INFO_T *info)
{
    if (frame == NULL || info == NULL) {
        return OPRT_INVALID_PARM;
    }
    *info = frame->info;
    return OPRT_OK;
}

OPERATE_RET tdl_camera_frame_copy(TDL_CAMERA_FRAME_HANDLE_T dst, TDL_CAMERA_FRAME_HANDLE_T src)
{
    uint32_t capacity;
    if (dst == NULL || src == NULL || dst->allocation == NULL || dst == src) {
        return OPRT_INVALID_PARM;
    }
    capacity           = dst->info.capacity;
    dst->info.data_len = 0U;
    if (src->info.data_len > capacity) {
        return OPRT_BUFFER_NOT_ENOUGH;
    }
    if (src->info.data_len != 0U && tkl_system_memcpy(dst->data, src->data, src->info.data_len) == NULL) {
        return OPRT_COM_ERROR;
    }
    dst->info          = src->info;
    dst->info.capacity = capacity;
    return OPRT_OK;
}

OPERATE_RET tdl_camera_frame_append(TDL_CAMERA_FRAME_HANDLE_T frame, const void *data, uint32_t len)
{
    if (frame == NULL || frame->allocation == NULL || (data == NULL && len != 0U)) {
        return OPRT_INVALID_PARM;
    }
    if (len > frame->info.capacity - frame->info.data_len) {
        return OPRT_BUFFER_NOT_ENOUGH;
    }
    if (len != 0U && tkl_system_memcpy(frame->data + frame->info.data_len, data, len) == NULL) {
        return OPRT_COM_ERROR;
    }
    frame->info.data_len += len;
    return OPRT_OK;
}

OPERATE_RET tdl_camera_frame_release(TDL_CAMERA_FRAME_HANDLE_T frame)
{
    if (frame == NULL || frame->allocation == NULL) {
        return OPRT_INVALID_PARM;
    }
    frame->free_data(frame->allocation);
    tal_free(frame);
    return OPRT_OK;
}
