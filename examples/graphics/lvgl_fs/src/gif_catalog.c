#include "gif_catalog.h"
#include "tkl_fs.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static bool gif_extension(const char *name)
{
    const char *ext = strrchr(name, '.');
    return ext && (ext[1] == 'g' || ext[1] == 'G') && (ext[2] == 'i' || ext[2] == 'I') &&
           (ext[3] == 'f' || ext[3] == 'F') && !ext[4];
}

static uint32_t inspect(gif_asset_t *asset, const char *name)
{
    int n = snprintf(asset->path, sizeof(asset->path), "F:" GIF_DIRECTORY "/%s", name);
    if (n < 0 || (size_t)n >= sizeof(asset->path)) return 0;

    TUYA_FILE file = tkl_fopen(asset->path + 2, "rb");
    if (!file) return 0;
    uint8_t header[13];
    int bytes = tkl_fread(header, sizeof(header), file);
    /* The LVGL decoder requires GIF89a and a global color table. */
    if (tkl_fclose(file) || bytes != sizeof(header) || memcmp(header, "GIF89a", 6) ||
        !(header[10] & 0x80)) return 0;
    asset->width = header[6] | (header[7] << 8);
    asset->height = header[8] | (header[9] << 8);
    uint32_t stride = gif_stride(asset->width);
    /* Bound memory use and keep the stride representable in LVGL's header. */
    if (!stride || stride > UINT16_MAX || asset->height > (1024U * 1024U) / stride) return 0;
    return stride * asset->height;
}

unsigned gif_catalog_scan(gif_asset_t assets[GIF_LIMIT], uint32_t *canvas_bytes)
{
    TUYA_DIR dir;
    TUYA_FILEINFO entry;
    unsigned count = 0;
    *canvas_bytes = 0;
    if (tkl_dir_open(GIF_DIRECTORY, &dir)) return 0;
    while (count < GIF_LIMIT && !tkl_dir_read(dir, &entry)) {
        const char *name;
        BOOL_T is_dir;
        if (tkl_dir_is_directory(entry, &is_dir) || is_dir || tkl_dir_name(entry, &name) ||
            !name || !gif_extension(name)) continue;
        uint32_t bytes = inspect(&assets[count], name);
        if (!bytes) continue;
        if (bytes > *canvas_bytes) *canvas_bytes = bytes;
        count++;
    }
    return tkl_dir_close(dir) ? 0 : count;
}
