#pragma once
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* After lv_init, register a persistent driver for paths such as F:/extflash/file.gif.
 * Mount the volume separately. Cache size is per open file, in bytes. */
lv_result_t lv_port_tkl_fs_register(lv_fs_drv_t *drv, char letter, uint32_t cache_size);
typedef struct {
    uint32_t submitted, misses, wait_ms, errors;
} lv_port_tkl_stream_stats_t;

/* Cumulative counters, sampled from the LVGL thread. */
lv_port_tkl_stream_stats_t lv_port_tkl_stream_stats(void);

/* Optional persistent worker. One active stream uses a 32 KiB window.
 * Small files and concurrent opens use synchronous TKL reads. */
lv_result_t lv_port_tkl_stream_register(lv_fs_drv_t *drv, char letter);

#ifdef __cplusplus
}
#endif
