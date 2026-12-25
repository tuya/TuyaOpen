/** Private TJpgDec interface. Row pointers are valid only during the callback. */
#ifndef TAL_IMAGE_JPEG_ROWS_H
#define TAL_IMAGE_JPEG_ROWS_H

#include "tuya_cloud_types.h"

typedef OPERATE_RET (*JPEG_RGB565_ROW_CB)(void *context, uint32_t y, const uint16_t *prev, const uint16_t *row);

/* Width and height must be the native JPEG dimensions divided by 2^scale. */
OPERATE_RET tal_image_jpeg_rgb565_rows(const uint8_t *data, uint32_t size, uint8_t scale,
                                      uint16_t width, uint16_t height, JPEG_RGB565_ROW_CB emit, void *context);
#endif
