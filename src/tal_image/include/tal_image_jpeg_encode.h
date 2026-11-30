/**
 * @file tal_image_jpeg_encode.h
 * @brief Streaming YUV422 JPEG encoding interface.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */
#ifndef TAL_IMAGE_JPEG_ENCODE_H
#define TAL_IMAGE_JPEG_ENCODE_H
#include "tuya_cloud_types.h"
#include "tuya_media_types.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Callbacks exchange SRAM only. They must return errors on short reads/writes. */
typedef struct {
    uint16_t            width;
    uint16_t            height;
    uint32_t            stride;
    TUYA_YUV422_ORDER_E order;
    uint8_t             quality; /* 1..100 */
    void               *context;
    OPERATE_RET (*read)(void *context, uint32_t offset, void *dst, uint32_t len);
    OPERATE_RET (*write)(void *context, const void *src, uint32_t len);
} TAL_IMAGE_JPEG_ENCODE_T;
/* Baseline 4:2:2 JPEG, bounded strip input/output and SRAM working memory. */
OPERATE_RET tal_image_jpeg_encode_yuv422(const TAL_IMAGE_JPEG_ENCODE_T *cfg);
#ifdef __cplusplus
}
#endif
#endif
