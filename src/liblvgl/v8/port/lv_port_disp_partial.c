/**
 * @file lv_port_disp_partial.c
 * @brief Partial (region-based) flush implementation for displays with VRAM
 *
 * Compiled only when ENABLE_LVGL_PARTIAL_FLUSH == 1.
 * Uses driver free_cb for async flush_ready signaling.
 */

#include "lv_port_disp_internal.h"

#if defined(ENABLE_LVGL_PARTIAL_FLUSH) && (ENABLE_LVGL_PARTIAL_FLUSH == 1)

/**********************
 *  STATIC FUNCTIONS
 **********************/

/**
 * @brief free_cb invoked by TDD driver when flush data consumption is complete
 *
 * For sync drivers (e.g. ESP32 RGB): called immediately inside tdl_disp_dev_flush.
 * For async drivers (e.g. SPI task): called from driver thread after transfer.
 */
static void __disp_partial_flush_done(TDL_DISP_FRAME_BUFF_T *frame_buff)
{
    LV_DISP_NODE_T *node = (LV_DISP_NODE_T *)frame_buff->free_arg;
    if (node) {
        lv_disp_flush_ready(&node->lv_disp_drv);
    }
}

/**********************
 *  INTERFACE IMPL
 **********************/

void lv_port_flush_init(LV_DISP_NODE_T *node)
{
    node->next_is_first_region = true;
    node->partial_fb.is_partial = true;
    node->partial_fb.fmt      = node->dev_info.fmt;
    node->partial_fb.free_cb  = __disp_partial_flush_done;
    node->partial_fb.free_arg = (void *)node;
}

void lv_port_flush_execute(LV_DISP_NODE_T *node, lv_disp_drv_t *disp_drv,
                           const lv_area_t *area, uint8_t *color_ptr)
{
    if (node->dev_info.is_swap) {
        tdl_disp_dev_rgb565_swap((uint16_t *)color_ptr,
                                 lv_area_get_width(area) * lv_area_get_height(area));
    }

    /* The descriptor is in use until free_cb. Keep the next flag separately. */
    node->partial_fb.is_first_region = node->next_is_first_region;
    node->next_is_first_region = lv_disp_flush_is_last(disp_drv);
    node->partial_fb.x_start = area->x1;
    node->partial_fb.y_start = area->y1;
    node->partial_fb.width   = lv_area_get_width(area);
    node->partial_fb.height  = lv_area_get_height(area);
    node->partial_fb.frame   = color_ptr;
    node->partial_fb.len     = node->partial_fb.width * node->partial_fb.height *
                               ((tdl_disp_get_fmt_bpp(node->dev_info.fmt) + 7) / 8);

    tdl_disp_dev_flush(node->dev_hdl, &node->partial_fb);

    /* lv_disp_flush_ready() will be called by __disp_partial_flush_done via free_cb */
}

void lv_port_flush_on_enable(LV_DISP_NODE_T *node)
{
    node->next_is_first_region = true;
}

void lv_port_flush_release(LV_DISP_NODE_T *node)
{
    /* No dynamic resources to free for partial flush */
    (void)node;
}

/* Partial flush does not use DMA2D; low-power hooks are no-ops (kept for a uniform API). */
void lv_port_flush_dma2d_deinit(void)
{
}

void lv_port_flush_dma2d_reinit(void)
{
}

#endif /* ENABLE_LVGL_PARTIAL_FLUSH */
