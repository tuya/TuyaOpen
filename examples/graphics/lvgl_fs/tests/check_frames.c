/* Host-only checks against the full ARGB compositor with padded row strides. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gifdec_rgb565.h"

void *lv_malloc(size_t n) { return malloc(n); }
void *lv_realloc(void *p, size_t n) { return realloc(p, n); }
void lv_free(void *p) { free(p); }

lv_fs_res_t lv_fs_open(lv_fs_file_t *f, const char *path, lv_fs_mode_t mode)
{
    (void)mode;
    f->file_d = fopen(path, "rb");
    return f->file_d ? LV_FS_RES_OK : LV_FS_RES_FS_ERR;
}

lv_fs_res_t lv_fs_close(lv_fs_file_t *f)
{
    return fclose(f->file_d) ? LV_FS_RES_FS_ERR : LV_FS_RES_OK;
}

lv_fs_res_t lv_fs_seek(lv_fs_file_t *f, uint32_t pos, lv_fs_whence_t origin)
{
    return fseek(f->file_d, pos, origin) ? LV_FS_RES_FS_ERR : LV_FS_RES_OK;
}

lv_fs_res_t lv_fs_tell(lv_fs_file_t *f, uint32_t *pos)
{
    *pos = ftell(f->file_d);
    return LV_FS_RES_OK;
}

lv_fs_res_t lv_fs_read(lv_fs_file_t *f, void *buf, uint32_t n, uint32_t *got)
{
    *got = fread(buf, 1, n, f->file_d);
    return ferror(f->file_d) ? LV_FS_RES_FS_ERR : LV_FS_RES_OK;
}

enum { STRIDE = 256, HEIGHT = 200 };
static uint32_t canvas[HEIGHT][STRIDE], reference[HEIGHT * STRIDE];
static uint16_t pixels[HEIGHT][STRIDE], panel[HEIGHT][STRIDE];

int main(int argc, char **argv)
{
    int frames = 0;
    assert(argc > 1);
    gifdec_canvas_t cv = {.data = canvas, .stride = sizeof(canvas[0]), .size = sizeof(canvas)};
    for (int i = 1; i < argc; i++) {
        gd_GIF *g = gifdec_open_file_with_canvas(argv[i], &cv);
        if (!g) return 1;
        for (int y = 0; y < g->height; y++)
            for (int x = 0; x < g->width; x++)
                panel[y][x] = pixels[y][x] = gifdec_rgb565(canvas[y][x]);
        for (;;) {
            lv_area_t restore = gifdec_restore_area(g), areas[GIFDEC_BANDS];
            g->loop_count = 1;
            int ret = gd_get_frame(g);
            if (ret < 0) return 2;
            if (!ret) break;
            unsigned count = gifdec_update_rgb565(g, (uint8_t *)pixels, sizeof(pixels[0]), restore, areas);
            for (unsigned k = 0; k < count; k++) {
                lv_area_t a = areas[k];
                assert(a.x1 >= 0 && a.x2 < g->width && a.y1 >= 0 && a.y2 < g->height);
                for (int y = a.y1; y <= a.y2; y++)
                    memcpy(&panel[y][a.x1], &pixels[y][a.x1], (a.x2 - a.x1 + 1) * sizeof(uint16_t));
            }
            for (int y = 0; y < g->height; y++)
                memcpy(reference + g->width * y, canvas[y], g->width * sizeof(uint32_t));
            gd_render_frame(g, (uint8_t *)reference);
            for (int y = 0; y < g->height; y++)
                for (int x = 0; x < g->width; x++)
                    assert(panel[y][x] == gifdec_rgb565(reference[y * g->width + x]));
            frames++;
        }
        gd_close_gif(g);
    }
    printf("%d files, %d frames matched\n", argc - 1, frames);
    return 0;
}
