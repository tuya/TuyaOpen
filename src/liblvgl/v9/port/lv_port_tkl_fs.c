/* Read-only LVGL access to mounted TKL volumes. */
#include "lv_port_tkl_fs.h"
#include "tkl_fs.h"
#include <limits.h>
#include <stdio.h>

static void *open_file(lv_fs_drv_t *drv, const char *path, lv_fs_mode_t mode)
{
    (void)drv;
    return mode == LV_FS_MODE_RD ? tkl_fopen(path, "rb") : NULL;
}

static lv_fs_res_t close_file(lv_fs_drv_t *drv, void *file)
{
    (void)drv;
    return tkl_fclose(file) ? LV_FS_RES_FS_ERR : LV_FS_RES_OK;
}

static lv_fs_res_t read_file(lv_fs_drv_t *drv, void *file, void *buf, uint32_t size, uint32_t *count)
{
    (void)drv;
    *count = 0;
    if (size > INT_MAX) return LV_FS_RES_INV_PARAM;
    int n = tkl_fread(buf, (int)size, file);
    if (n < 0) return LV_FS_RES_FS_ERR;
    *count = (uint32_t)n;
    return LV_FS_RES_OK;
}

static lv_fs_res_t seek_file(lv_fs_drv_t *drv, void *file, uint32_t pos, lv_fs_whence_t origin)
{
    (void)drv;
    int whence;
    switch (origin) {
    case LV_FS_SEEK_SET: whence = SEEK_SET; break;
    case LV_FS_SEEK_CUR: whence = SEEK_CUR; break;
    case LV_FS_SEEK_END: whence = SEEK_END; break;
    default: return LV_FS_RES_INV_PARAM;
    }
    return tkl_fseek(file, pos, whence) ? LV_FS_RES_FS_ERR : LV_FS_RES_OK;
}

static lv_fs_res_t tell_file(lv_fs_drv_t *drv, void *file, uint32_t *pos)
{
    (void)drv;
    int64_t offset = tkl_ftell(file);
    if (offset < 0 || offset > UINT32_MAX) return LV_FS_RES_FS_ERR;
    *pos = (uint32_t)offset;
    return LV_FS_RES_OK;
}

lv_result_t lv_port_tkl_fs_register(lv_fs_drv_t *drv, char letter, uint32_t cache_size)
{
    if (!drv || letter < 'A' || letter > 'Z' || lv_fs_get_drv(letter) || cache_size > INT_MAX)
        return LV_RESULT_INVALID;
    lv_fs_drv_init(drv);
    drv->letter = letter;
    drv->cache_size = cache_size;
    drv->open_cb = open_file;
    drv->close_cb = close_file;
    drv->read_cb = read_file;
    drv->seek_cb = seek_file;
    drv->tell_cb = tell_file;
    lv_fs_drv_register(drv);
    return LV_RESULT_OK;
}
