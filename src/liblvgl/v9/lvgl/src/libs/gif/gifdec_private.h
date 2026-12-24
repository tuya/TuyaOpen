/**
 * @file gifdec_private.h
 * @brief Private GIF decoder extensions used by the LVGL GIF widget.
 */

#ifndef GIFDEC_PRIVATE_H
#define GIFDEC_PRIVATE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

#include "gifdec.h"

typedef struct {
    void * data;
    size_t size;
    uint32_t stride;
} gifdec_canvas_t;

gd_GIF * gifdec_open_data_with_canvas(const void * data, const gifdec_canvas_t * canvas);
gd_GIF * gifdec_open_file_with_canvas(const char * fname, const gifdec_canvas_t * canvas);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* GIFDEC_PRIVATE_H */
