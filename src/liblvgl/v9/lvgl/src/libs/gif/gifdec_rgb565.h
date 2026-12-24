/* RGB565 output for external canvases. Keep the ARGB canvas at the disposal
 * boundary so that "restore previous" never needs another full-frame copy. */
#ifndef GIFDEC_RGB565_H
#define GIFDEC_RGB565_H

#include "gifdec_private.h"
#include "../../misc/lv_area.h"
#include "../../misc/lv_math.h"

#define GIFDEC_BANDS 4

static inline uint16_t gifdec_rgb565(uint32_t c)
{
    return (c >> 24) ? (uint16_t)(((c >> 8) & 0xf800U) | ((c >> 5) & 0x07e0U) | ((c >> 3) & 31U)) : 0;
}

/* Capture before gd_get_frame replaces the old frame descriptor. */
static inline lv_area_t gifdec_restore_area(const gd_GIF * g)
{
    if(g->gce.disposal == 2 || g->gce.disposal == 3)
        return (lv_area_t){g->fx, g->fy, g->fx + g->fw - 1, g->fy + g->fh - 1};
    return (lv_area_t){0, 0, -1, -1};
}

static inline uint32_t gifdec_pixels(lv_area_t a)
{
    return (uint32_t)(a.x2 - a.x1 + 1) * (a.y2 - a.y1 + 1);
}

/* Stride in bytes. Output must already contain the preceding displayed frame. */
static unsigned gifdec_update_rgb565(const gd_GIF * g, uint8_t * output, uint32_t stride,
                                     lv_area_t restore, lv_area_t areas[GIFDEC_BANDS])
{
    uint16_t palette[256];
    for(int i = 0; i < 256; ++i) {
        const uint8_t * c = g->palette->colors + 3 * i;
        palette[i] = (uint16_t)(((c[0] & 248U) << 8) | ((c[1] & 252U) << 3) | (c[2] >> 3));
    }
    const int transparent = g->gce.transparency ? g->gce.tindex : -1;
    const int right = g->fx + g->fw - 1, bottom = g->fy + g->fh - 1;
    unsigned count = 0;
    for(int band = 0; band < GIFDEC_BANDS; ++band) {
        lv_area_t a = {g->width, g->height, -1, -1};
        int end = (band + 1) * g->height / GIFDEC_BANDS;
        for(int y = band * g->height / GIFDEC_BANDS; y < end; ++y) {
            bool current = y >= g->fy && y <= bottom;
            bool reset = y >= restore.y1 && y <= restore.y2;
            if(!current && !reset) continue;
            int left = current ? g->fx : restore.x1;
            int last = current ? right : restore.x2;
            if(reset) {
                left = LV_MIN(left, restore.x1);
                last = LV_MAX(last, restore.x2);
            }
            uint16_t * dst = (uint16_t *)(output + y * stride);
            const uint8_t * src = g->frame + (uint32_t)y * g->width;
            const volatile uint32_t * bg = (const volatile uint32_t *)g->canvas + y * g->canvas_stride;
            int first_change = g->width, last_change = -1;
            for(int x = left; x <= last; ++x) {
                uint16_t value;
                if(current && x >= g->fx && x <= right && src[x] != transparent)
                    value = palette[src[x]];
                else if(reset && x >= restore.x1 && x <= restore.x2)
                    value = gifdec_rgb565(bg[x]);
                else continue;
                if(dst[x] == value) continue;
                dst[x] = value;
                first_change = LV_MIN(first_change, x);
                last_change = x;
            }
            if(last_change < 0) continue;
            a.x1 = LV_MIN(a.x1, first_change);
            a.x2 = LV_MAX(a.x2, last_change);
            a.y1 = LV_MIN(a.y1, y);
            a.y2 = y;
        }
        if(a.x2 < 0) continue;
        if(count) {
            lv_area_t prev = areas[count - 1];
            lv_area_t merged = {LV_MIN(prev.x1, a.x1), prev.y1, LV_MAX(prev.x2, a.x2), a.y2};
            /* Bound extra pixels sent to save one display transaction. */
            if(gifdec_pixels(merged) <= gifdec_pixels(prev) + gifdec_pixels(a) + 1024U) {
                areas[count - 1] = merged;
                continue;
            }
        }
        areas[count++] = a;
    }
    return count;
}

#endif
