/**
 * @file lv_gifenc.c
 *
 */

/*********************
 *      INCLUDES
 *********************/
#include "lv_gif.h"
#if LV_USE_GIF

#include "gifdec.h"
#include "gifdec_rgb565.h"

/*********************
 *      DEFINES
 *********************/
#define MY_CLASS (&lv_gif_class)

/**********************
 *      TYPEDEFS
 **********************/

/**********************
 *  STATIC PROTOTYPES
 **********************/
static void lv_gif_constructor(const lv_obj_class_t * class_p, lv_obj_t * obj);
static void lv_gif_destructor(const lv_obj_class_t * class_p, lv_obj_t * obj);
static void next_frame_task_cb(lv_timer_t * t);
static void release_display_data(lv_gif_t * gifobj);
static bool init_display_data(lv_gif_t * gifobj);
static void convert_external_canvas(lv_gif_t * gifobj);

/**********************
 *  STATIC VARIABLES
 **********************/

const lv_obj_class_t lv_gif_class = {
    .constructor_cb = lv_gif_constructor,
    .destructor_cb = lv_gif_destructor,
    .instance_size = sizeof(lv_gif_t),
    .base_class = &lv_image_class,
    .name = "gif",
};

/**********************
 *      MACROS
 **********************/

/**********************
 *   GLOBAL FUNCTIONS
 **********************/

lv_obj_t * lv_gif_create(lv_obj_t * parent)
{

    LV_LOG_INFO("begin");
    lv_obj_t * obj = lv_obj_class_create_obj(MY_CLASS, parent);
    lv_obj_class_init_obj(obj);
    return obj;
}

void lv_gif_set_src(lv_obj_t * obj, const void * src)
{
    lv_gif_t * gifobj = (lv_gif_t *) obj;

    lv_timer_pause(gifobj->timer);
    /*Close previous gif if any*/
    if(gifobj->gif) {
        lv_image_cache_drop(lv_image_get_src(obj));

        gd_close_gif(gifobj->gif);
        gifobj->gif = NULL;
        if(!gifobj->external_draw_buf) gifobj->imgdsc.data = NULL;
    }
    release_display_data(gifobj);

    gifdec_canvas_t canvas;
    const gifdec_canvas_t * canvas_p = NULL;
    if(gifobj->external_draw_buf) {
        canvas.data = gifobj->external_canvas.data;
        canvas.size = gifobj->external_canvas.data_size;
        canvas.stride = gifobj->external_canvas.header.stride;
        canvas_p = &canvas;
    }

    if(lv_image_src_get_type(src) == LV_IMAGE_SRC_VARIABLE) {
        const lv_image_dsc_t * img_dsc = src;
        gifobj->gif = canvas_p == NULL ? gd_open_gif_data(img_dsc->data) :
                                       gifdec_open_data_with_canvas(img_dsc->data, canvas_p);
    }
    else if(lv_image_src_get_type(src) == LV_IMAGE_SRC_FILE) {
        gifobj->gif = canvas_p == NULL ? gd_open_gif_file(src) :
                                       gifdec_open_file_with_canvas(src, canvas_p);
    }
    if(gifobj->gif == NULL) {
        LV_LOG_WARN("Couldn't load the source");
        return;
    }

    if(gifobj->external_draw_buf) {
        if(gifobj->external_canvas.header.w != gifobj->gif->width ||
           gifobj->external_canvas.header.h != gifobj->gif->height) {
            LV_LOG_WARN("Draw buffer dimensions do not match the GIF");
            gd_close_gif(gifobj->gif);
            gifobj->gif = NULL;
            return;
        }
        if(!init_display_data(gifobj)) {
            gd_close_gif(gifobj->gif);
            gifobj->gif = NULL;
            return;
        }
        convert_external_canvas(gifobj);
    }
    else {
        gifobj->imgdsc.data = gifobj->gif->canvas;
        gifobj->imgdsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
        gifobj->imgdsc.header.h = gifobj->gif->height;
        gifobj->imgdsc.header.w = gifobj->gif->width;
    }
    gifobj->last_call = lv_tick_get();

    lv_image_set_src(obj, &gifobj->imgdsc);

    lv_timer_resume(gifobj->timer);
    lv_timer_reset(gifobj->timer);

    next_frame_task_cb(gifobj->timer);

}

lv_result_t lv_gif_set_draw_buf(lv_obj_t * obj, const lv_draw_buf_t * draw_buf)
{
    LV_ASSERT_OBJ(obj, MY_CLASS);
    lv_gif_t * gifobj = (lv_gif_t *) obj;

    if(gifobj->gif != NULL) {
        LV_LOG_WARN("Set the draw buffer before the GIF source");
        return LV_RESULT_INVALID;
    }

    if(draw_buf == NULL) {
        gifobj->partial_refresh = false;
        gifobj->external_draw_buf = false;
        lv_memzero(&gifobj->external_canvas, sizeof(gifobj->external_canvas));
        lv_memzero(&gifobj->imgdsc, sizeof(gifobj->imgdsc));
        return LV_RESULT_OK;
    }

    const lv_image_header_t * header = &draw_buf->header;
    if(draw_buf->data == NULL || header->w == 0U || header->h == 0U ||
       header->cf != LV_COLOR_FORMAT_ARGB8888 ||
       header->stride < header->w * sizeof(lv_color32_t) ||
       (header->stride & 3U) != 0U || ((uintptr_t)draw_buf->data & 3U) != 0U ||
       (header->flags & LV_IMAGE_FLAGS_ALLOCATED) != 0U) {
        return LV_RESULT_INVALID;
    }

    const uint8_t * unaligned = draw_buf->unaligned_data != NULL ?
                                draw_buf->unaligned_data : draw_buf->data;
    if((uintptr_t)draw_buf->data < (uintptr_t)unaligned) return LV_RESULT_INVALID;
    const uintptr_t offset = (uintptr_t)draw_buf->data - (uintptr_t)unaligned;
    if(offset > draw_buf->data_size) return LV_RESULT_INVALID;
    const uint32_t data_size = draw_buf->data_size - (uint32_t)offset;
    if((uint64_t)header->stride * header->h > data_size) return LV_RESULT_INVALID;

    gifobj->external_canvas = *draw_buf;
    gifobj->external_canvas.data_size = data_size;
    gifobj->external_draw_buf = true;
    return LV_RESULT_OK;
}

lv_result_t lv_gif_set_partial_refresh(lv_obj_t * obj, bool enabled, lv_gif_profile_t * profile)
{
    LV_ASSERT_OBJ(obj, MY_CLASS);
    lv_gif_t * gifobj = (lv_gif_t *)obj;
    if(gifobj->gif || (enabled && !gifobj->external_draw_buf)) return LV_RESULT_INVALID;
    if(profile && (!profile->clock_ticks || !profile->ticks_per_us)) return LV_RESULT_INVALID;
    gifobj->partial_refresh = enabled;
    gifobj->profile = profile;
    return LV_RESULT_OK;
}

void lv_gif_restart(lv_obj_t * obj)
{
    lv_gif_t * gifobj = (lv_gif_t *) obj;

    if(gifobj->gif == NULL) {
        LV_LOG_WARN("Gif resource not loaded correctly");
        return;
    }

    gd_rewind(gifobj->gif);
    if(gifobj->partial_refresh) lv_timer_set_period(gifobj->timer, 10);
    if(gifobj->external_draw_buf) {
        convert_external_canvas(gifobj);
        lv_image_cache_drop(lv_image_get_src(obj));
        lv_obj_invalidate(obj);
    }
    lv_timer_resume(gifobj->timer);
    lv_timer_reset(gifobj->timer);
}

void lv_gif_pause(lv_obj_t * obj)
{
    lv_gif_t * gifobj = (lv_gif_t *) obj;
    lv_timer_pause(gifobj->timer);
}

void lv_gif_resume(lv_obj_t * obj)
{
    lv_gif_t * gifobj = (lv_gif_t *) obj;

    if(gifobj->gif == NULL) {
        LV_LOG_WARN("Gif resource not loaded correctly");
        return;
    }

    lv_timer_resume(gifobj->timer);
}

/**********************
 *   STATIC FUNCTIONS
 **********************/

static void lv_gif_constructor(const lv_obj_class_t * class_p, lv_obj_t * obj)
{
    LV_UNUSED(class_p);

    lv_gif_t * gifobj = (lv_gif_t *) obj;

    gifobj->gif = NULL;
    gifobj->partial_refresh = false;
    gifobj->external_draw_buf = false;
    gifobj->display_data = NULL;
    gifobj->display_data_size = 0U;
    lv_memzero(&gifobj->external_canvas, sizeof(gifobj->external_canvas));
    lv_memzero(&gifobj->imgdsc, sizeof(gifobj->imgdsc));
    gifobj->profile = NULL;
    gifobj->timer = lv_timer_create(next_frame_task_cb, 10, obj);
    lv_timer_pause(gifobj->timer);
}

static void lv_gif_destructor(const lv_obj_class_t * class_p, lv_obj_t * obj)
{
    LV_UNUSED(class_p);
    lv_gif_t * gifobj = (lv_gif_t *) obj;

    lv_image_cache_drop(lv_image_get_src(obj));

    if(gifobj->gif)
        gd_close_gif(gifobj->gif);
    release_display_data(gifobj);
    lv_timer_delete(gifobj->timer);
}

static void release_display_data(lv_gif_t * gifobj)
{
    if(gifobj->display_data != NULL) {
        lv_free(gifobj->display_data);
        gifobj->display_data = NULL;
    }
    gifobj->display_data_size = 0U;
    gifobj->imgdsc.data = NULL;
}

static bool init_display_data(lv_gif_t * gifobj)
{
    const uint32_t stride = lv_draw_buf_width_to_stride(gifobj->gif->width, LV_COLOR_FORMAT_RGB565);
    const uint64_t data_size = (uint64_t)stride * gifobj->gif->height;
    if(stride == 0U || data_size == 0U || data_size > UINT32_MAX) return false;

    void * data = lv_malloc((size_t)data_size);
    if(data == NULL) return false;
    if(lv_draw_buf_init(&gifobj->imgdsc, gifobj->gif->width, gifobj->gif->height,
                        LV_COLOR_FORMAT_RGB565, stride, data, (uint32_t)data_size) != LV_RESULT_OK) {
        lv_free(data);
        return false;
    }

    gifobj->display_data = data;
    gifobj->display_data_size = (uint32_t)data_size;
    return true;
}

static void convert_external_canvas(lv_gif_t * gifobj)
{
    if(!gifobj->external_draw_buf || gifobj->gif == NULL || gifobj->display_data == NULL) return;

    const gd_GIF * gif = gifobj->gif;
    const volatile uint32_t * canvas = (const volatile uint32_t *)gif->canvas;
    uint8_t * display = gifobj->display_data;
    for(uint32_t y = 0; y < gif->height; ++y) {
        const volatile uint32_t * src = canvas + y * gif->canvas_stride;
        uint16_t * dest = (uint16_t *)(display + y * gifobj->imgdsc.header.stride);
        for(uint32_t x = 0; x < gif->width; ++x) {
            dest[x] = gifdec_rgb565(src[x]);
        }
    }
}

static void invalidate_changes(lv_obj_t * obj, gd_GIF * gif, lv_area_t * areas, unsigned count)
{
    if(lv_obj_get_width(obj) != gif->width || lv_obj_get_height(obj) != gif->height ||
       lv_image_get_offset_x(obj) || lv_image_get_offset_y(obj) || lv_image_get_rotation(obj) ||
       lv_image_get_scale_x(obj) != 256 || lv_image_get_scale_y(obj) != 256) {
        lv_obj_invalidate(obj);
        return;
    }
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    for(unsigned i = 0; i < count; ++i) {
        lv_area_move(&areas[i], coords.x1, coords.y1);
        lv_obj_invalidate_area(obj, &areas[i]);
    }
}

static void next_frame_task_cb(lv_timer_t * t)
{
    lv_obj_t * obj = t->user_data;
    lv_gif_t * gifobj = (lv_gif_t *)obj;
    gd_GIF * gif = gifobj->gif;
    if(!gif) return;
    /* The partial path schedules the exact delay on the timer itself. */
    if(!gifobj->partial_refresh && lv_tick_elaps(gifobj->last_call) < gif->gce.delay * 10U) return;
    gifobj->last_call = lv_tick_get();

    lv_gif_profile_t * p = gifobj->profile;
    lv_area_t restore = gifdec_restore_area(gif);
    uint32_t start = p ? p->clock_ticks() : 0;
    int has_next = gd_get_frame(gif);
    if(has_next <= 0) {
        lv_timer_pause(t);
        if(has_next == 0) lv_obj_send_event(obj, LV_EVENT_READY, NULL);
        else if(p) p->errors++;
        return;
    }
    if(p) {
        uint32_t now = p->clock_ticks();
        p->decode_us += (now - start) / p->ticks_per_us;
        start = now;
    }

    lv_area_t areas[GIFDEC_BANDS];
    unsigned count = 0;
    if(gifobj->partial_refresh) {
        count = gifdec_update_rgb565(gif, gifobj->display_data, gifobj->imgdsc.header.stride, restore, areas);
        lv_timer_set_period(t, LV_MAX(10U, gif->gce.delay * 10U));
    }
    else {
        gd_render_frame(gif, gifobj->external_draw_buf ? gif->canvas : (uint8_t *)gifobj->imgdsc.data);
        if(gifobj->external_draw_buf) convert_external_canvas(gifobj);
    }
    if(p) {
        p->convert_us += (p->clock_ticks() - start) / p->ticks_per_us;
        p->frames++;
    }
    lv_image_cache_drop(lv_image_get_src(obj));
    if(gifobj->partial_refresh) invalidate_changes(obj, gif, areas, count);
    else lv_obj_invalidate(obj);
}

#endif /*LV_USE_GIF*/
