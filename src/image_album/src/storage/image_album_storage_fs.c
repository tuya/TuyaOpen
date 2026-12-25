/**
 * @file image_album_storage_fs.c
 * @brief Filesystem album instances and the legacy SD adapter.
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#include <stdio.h>
#include <string.h>
#include "image_album_priv.h"
#include "tal_log.h"
#include "tkl_fs.h"

#define ALBUM_FS_DIR_SIZE  (ALBUM_FS_ROOT_MAX_LEN + ALBUM_NAME_MAX_LEN + 2)
#define ALBUM_FS_PATH_SIZE (ALBUM_FS_DIR_SIZE + ALBUM_FILENAME_MAX_LEN + 1)
#define ALBUM_FS_PENDING   ".album.tmp"

#if defined(ENABLE_IMAGE_ALBUM_STORAGE_SD) && ENABLE_IMAGE_ALBUM_STORAGE_SD
#define ALBUM_LEGACY_SD 1
#else
#define ALBUM_LEGACY_SD 0
#endif

/***********************************************************
***********************typedef define***********************
***********************************************************/
typedef struct {
    char root_path[ALBUM_FS_DIR_SIZE];
    bool_t mounted;
    bool_t ram_fallback;
} ALBUM_STORAGE_FS_CTX_T;

typedef enum {
    ALBUM_FS_PATH_FILE = 0,
    ALBUM_FS_PATH_MEMORY,
} ALBUM_FS_PATH_KIND_E;

typedef struct {
    ALBUM_FS_PATH_KIND_E kind;
    union {
        char    *file;
        uint8_t *memory;
    } data;
} ALBUM_FS_PATH_T;

/***********************************************************
***********************function define**********************
***********************************************************/

/**
 * @brief Append @a filename to directory path @a dir_path
 */
static OPERATE_RET __build_file_path(const char *dir_path, const char *filename,
                                     char *path, size_t path_len)
{
    if (dir_path == NULL || filename == NULL || path == NULL || path_len == 0) {
        return OPRT_INVALID_PARM;
    }

    size_t dir_len = strlen(dir_path);
    const char *sep = (dir_len > 0 && dir_path[dir_len - 1] == '/') ? "" : "/";
    int n = snprintf(path, path_len, "%s%s%s", dir_path, sep, filename);
    if (n < 0 || (size_t)n >= path_len) {
        return OPRT_BUFFER_NOT_ENOUGH;
    }

    return OPRT_OK;
}

#if ALBUM_LEGACY_SD
static OPERATE_RET __fs_save_to_memory(const uint8_t *data, size_t size, void **path)
{
    const IMAGE_ALBUM_MEM_OPS_T *ops = image_album_mem_ops_get();
    ALBUM_FS_PATH_T *path_ctx = (ALBUM_FS_PATH_T *)Malloc(sizeof(ALBUM_FS_PATH_T));
    uint8_t *buf = NULL;

    if (path_ctx == NULL) {
        return OPRT_MALLOC_FAILED;
    }

    buf = (uint8_t *)ops->alloc((size + 3U) & ~(size_t)3U);
    if (buf == NULL) {
        Free(path_ctx);
        return OPRT_MALLOC_FAILED;
    }

    if (ops->copy(buf, data, size) == NULL) {
        ops->free(buf);
        Free(path_ctx);
        return OPRT_COM_ERROR;
    }

    path_ctx->kind = ALBUM_FS_PATH_MEMORY;
    path_ctx->data.memory = buf;
    *path = path_ctx;

    return OPRT_OK;
}
#endif

static bool_t valid_component(const char *name)
{
    return name && *name && !strpbrk(name, "/\\:") && strcmp(name, ".") && strcmp(name, "..") &&
           strcmp(name, ALBUM_FS_PENDING);
}

static OPERATE_RET fs_init(const char *root, const char *album_name, bool_t legacy_sd, void **handle)
{
    if (!valid_component(album_name) || handle == NULL) {
        return OPRT_INVALID_PARM;
    }
    ALBUM_STORAGE_FS_CTX_T *ctx = Malloc(sizeof(*ctx));
    if (!ctx) {
        return OPRT_MALLOC_FAILED;
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->ram_fallback = legacy_sd;
    OPERATE_RET rt = __build_file_path(root, album_name, ctx->root_path, sizeof(ctx->root_path));
    if (rt != OPRT_OK) {
        Free(ctx);
        return rt;
    }

#if ALBUM_LEGACY_SD
    if (legacy_sd) {
        rt = tkl_fs_mount(root, DEV_SDCARD);
    }
#endif
    if (rt == OPRT_OK) {
        BOOL_T exists = FALSE;
        tkl_fs_is_exist(ctx->root_path, &exists);
        if (!exists) {
            rt = tkl_fs_mkdir(ctx->root_path);
        }
    }
    if (rt != OPRT_OK) {
        if (!legacy_sd) {
            Free(ctx);
            return rt;
        }
        PR_WARN("SD album unavailable, falling back to memory");
    } else {
        ctx->mounted = TRUE;
        PR_NOTICE("Album directory: %s", ctx->root_path);
    }
    *handle = ctx;
    return OPRT_OK;
}

OPERATE_RET album_storage_fs_init(const char *root, const char *album_name, void **handle)
{
    return fs_init(root, album_name, FALSE, handle);
}

static OPERATE_RET default_fs_init(char *album_name, void **handle)
{
    return fs_init(ALBUM_FS_DEFAULT_ROOT, album_name, ALBUM_LEGACY_SD, handle);
}

static void __fs_deinit(void *handle)
{
    Free(handle);
}

/* The album mutex serializes writes. Publish only a completely closed file. */
static OPERATE_RET write_picture(const ALBUM_STORAGE_FS_CTX_T *ctx, const char *file,
                                 const uint8_t *data, size_t size)
{
    char pending[ALBUM_FS_PATH_SIZE];
    const char *target = file;
    if (!ctx->ram_fallback) {
        BOOL_T exists = FALSE;
        if (tkl_fs_is_exist(file, &exists) != 0 || exists) {
            return OPRT_FILE_OPEN_FAILED;
        }
        OPERATE_RET rt = __build_file_path(ctx->root_path, ALBUM_FS_PENDING, pending, sizeof(pending));
        if (rt != OPRT_OK) {
            return rt;
        }
        target = pending;
    }
    TUYA_FILE fp = tkl_fopen(target, "wb");
    if (fp == NULL) {
        return OPRT_FILE_OPEN_FAILED;
    }
    int written = tkl_fwrite((void *)data, (int)size, fp);
    int closed = tkl_fclose(fp);
    if (written != (int)size || closed != 0 || (!ctx->ram_fallback && tkl_fs_rename(target, file) != 0)) {
        tkl_fs_remove(target);
        return OPRT_FILE_WRITE_FAILED;
    }
    return OPRT_OK;
}

/* Keep the exact path and its handle in one allocation, including during recovery. */
static OPERATE_RET make_file_entry(const char *root, const char *name, ALBUM_FS_PATH_T **out)
{
    size_t len = strlen(root) + strlen(name) + 2;
    ALBUM_FS_PATH_T *entry = Malloc(sizeof(*entry) + len);
    if (!entry) {
        return OPRT_MALLOC_FAILED;
    }
    entry->kind = ALBUM_FS_PATH_FILE;
    entry->data.file = (char *)(entry + 1);
    OPERATE_RET rt = __build_file_path(root, name, entry->data.file, len);
    if (rt != OPRT_OK) {
        Free(entry);
        return rt;
    }
    *out = entry;
    return OPRT_OK;
}

static OPERATE_RET __fs_save(void *handle, const char *filename, const uint8_t *data, size_t size, void **path)
{
    ALBUM_STORAGE_FS_CTX_T *ctx = handle;
    if (!ctx || !path || !valid_component(filename) || !data || !size || size > INT32_MAX) {
        return OPRT_INVALID_PARM;
    }
#if ALBUM_LEGACY_SD
    if (!ctx->mounted) {
        return __fs_save_to_memory(data, size, path);
    }
#endif
    ALBUM_FS_PATH_T *entry = NULL;
    OPERATE_RET rt = make_file_entry(ctx->root_path, filename, &entry);
    if (rt != OPRT_OK) {
        return rt;
    }
    rt = write_picture(ctx, entry->data.file, data, size);
    if (rt != OPRT_OK) {
        PR_WARN("Album write failed for %s, rt=%d", filename, rt);
        Free(entry);
#if ALBUM_LEGACY_SD
        if (ctx->ram_fallback) {
            return __fs_save_to_memory(data, size, path);
        }
#endif
        return rt;
    }
    *path = entry;
    return OPRT_OK;
}

/**
 * @brief Read picture bytes from file path
 * @param[in] handle Backend context (unused)
 * @param[in] path Full path (char *)
 * @param[in] size Bytes to read
 * @param[out] buf Output buffer
 * @return OPRT_OK on success
 */
static OPERATE_RET __fs_read(void *handle, void *path, size_t size, uint8_t *buf)
{
    (void)handle;

    if (path == NULL || buf == NULL || size == 0) {
        return OPRT_INVALID_PARM;
    }

    const ALBUM_FS_PATH_T *path_ctx = (const ALBUM_FS_PATH_T *)path;

#if ALBUM_LEGACY_SD
    if (path_ctx->kind == ALBUM_FS_PATH_MEMORY) {
        if (image_album_mem_ops_get()->copy(buf, path_ctx->data.memory, size) == NULL) {
            return OPRT_COM_ERROR;
        }
        return OPRT_OK;
    }
#endif
    const char *fpath = path_ctx->data.file;
    TUYA_FILE fp = tkl_fopen(fpath, "rb");
    if (fp == NULL) {
        return OPRT_FILE_OPEN_FAILED;
    }

    int rd = tkl_fread(buf, (int)size, fp);
    tkl_fclose(fp);

    if (rd != (int)size) {
        PR_ERR("tkl_fread failed: %s, expect %u got %d", fpath, (unsigned)size, rd);
        return OPRT_COM_ERROR;
    }

    return OPRT_OK;
}

/* Drop the in-memory reference without unlinking a persistent photo. */
void album_storage_fs_release(void *path)
{
    ALBUM_FS_PATH_T *entry = path;
#if ALBUM_LEGACY_SD
    if (entry->kind == ALBUM_FS_PATH_MEMORY) {
        image_album_mem_ops_get()->free(entry->data.memory);
    }
#endif
    Free(entry);
}

/**
 * @brief Delete file and free path string
 * @param[in] handle Backend context (unused)
 * @param[in] path Full path allocated by save()
 * @return OPRT_OK on success
 */
static OPERATE_RET __fs_remove(void *handle, void *path)
{
    (void)handle;

    if (path == NULL) {
        return OPRT_INVALID_PARM;
    }

    ALBUM_FS_PATH_T *path_ctx = (ALBUM_FS_PATH_T *)path;

    OPERATE_RET rt = OPRT_OK;
    if (path_ctx->kind == ALBUM_FS_PATH_FILE) {
        rt = tkl_fs_remove(path_ctx->data.file);
        if (rt != OPRT_OK) {
            PR_ERR("Cannot remove album file %s", path_ctx->data.file);
            return rt;
        }
    }
    album_storage_fs_release(path);
    return rt;
}

/**
 * @brief Recover previously stored pictures from the album directory
 * @param[in] handle Backend context
 * @param[in] cb Per-item callback
 * @param[in] user_data Opaque context for @a cb
 * @return OPRT_OK on success (including empty directory)
 */
static OPERATE_RET __fs_recover(void *handle, ALBUM_STORAGE_RECOVER_CB cb, void *user_data)
{
    ALBUM_STORAGE_FS_CTX_T *ctx = (ALBUM_STORAGE_FS_CTX_T *)handle;

    if (ctx == NULL || cb == NULL) {
        return OPRT_INVALID_PARM;
    }

    if (!ctx->mounted) {
        return OPRT_OK;
    }

    TUYA_DIR dir = NULL;
    int rt = tkl_dir_open(ctx->root_path, &dir);
    if (rt != OPRT_OK || dir == NULL) {
        return ctx->ram_fallback ? OPRT_OK : OPRT_FILE_OPEN_FAILED;
    }

    OPERATE_RET result = OPRT_OK;
    TUYA_FILEINFO info = NULL;
    while (tkl_dir_read(dir, &info) == OPRT_OK) {
        const char *name = NULL;
        if (tkl_dir_name(info, &name) != OPRT_OK || !valid_component(name) ||
            strlen(name) >= ALBUM_FILENAME_MAX_LEN) {
            continue;
        }

        ALBUM_FS_PATH_T *path_ctx = NULL;
        result = make_file_entry(ctx->root_path, name, &path_ctx);
        if (result != OPRT_OK) {
            break;
        }
        int fsize = tkl_fgetsize(path_ctx->data.file);
        if (fsize <= 0) {
            Free(path_ctx);
            continue;
        }

        ALBUM_STORAGE_RECOVER_ITEM_T item = {
            .filename  = name,
            .file_size = (size_t)fsize,
            .path      = path_ctx,
        };

        OPERATE_RET cb_rt = cb(&item, user_data);
        if (cb_rt != OPRT_OK) {
            Free(path_ctx);
            result = cb_rt;
            break;
        }
    }

    tkl_dir_close(dir);
    return result;
}

const IMAGE_ALBUM_STORAGE_INTFS_T g_album_storage_fs = {
    .type    = IMAGE_ALBUM_STORAGE_TP_SD,
    .init    = default_fs_init,
    .deinit  = __fs_deinit,
    .save    = __fs_save,
    .read    = __fs_read,
    .remove  = __fs_remove,
    .recover = __fs_recover,
};
