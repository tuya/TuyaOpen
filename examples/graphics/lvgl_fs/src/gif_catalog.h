#pragma once

#include <stdint.h>

#define GIF_ROOT "/extflash"
#define GIF_DIRECTORY GIF_ROOT "/animations"
#define GIF_LIMIT 32

typedef struct {
    char path[160];
    uint16_t width, height;
} gif_asset_t;

static inline uint32_t gif_stride(uint16_t width)
{
    return (width * 4U + 31U) & ~31U;
}

/* Returns the number of usable headers and the largest padded canvas size. */
unsigned gif_catalog_scan(gif_asset_t assets[GIF_LIMIT], uint32_t *canvas_bytes);
