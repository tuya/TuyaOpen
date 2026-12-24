/* Optional read-ahead for immutable TKL files. LVGL serializes the callbacks.
 * Only the worker touches the physical file position between open and close. */
#include "lv_port_tkl_fs.h"
#include "tal_api.h"
#include "tkl_fs.h"
#include <stdio.h>
#include <string.h>

enum { BLOCK = 16384, SLOTS = 2 };

typedef struct {
    TUYA_FILE file;
    uint32_t size, pos;
    uint32_t tags[SLOTS];
    uint8_t *cache;
    uint32_t pending;
    int result;
} stream_t;

static stream_t stream;
static THREAD_HANDLE reader;
static SEM_HANDLE request, complete;

/* SWD diagnostics, cumulative over file switches. */
static lv_port_tkl_stream_stats_t read_ahead_stats;

lv_port_tkl_stream_stats_t lv_port_tkl_stream_stats(void)
{
    return read_ahead_stats;
}

static void read_worker(void *arg)
{
    (void)arg;
    for (;;) {
        if (tal_semaphore_wait(request, SEM_WAIT_FOREVER) != OPRT_OK) continue;
        uint32_t index = stream.pending;
        uint32_t start = index * BLOCK;
        int bytes = (int)LV_MIN(stream.size - start, BLOCK);
        uint8_t *dst = stream.cache + (index % SLOTS) * BLOCK;
        stream.result = -1;
        if (tkl_ftell(stream.file) == start || !tkl_fseek(stream.file, start, SEEK_SET)) {
            if (tkl_fread(dst, bytes, stream.file) == bytes) stream.result = 0;
        }
        tal_semaphore_post(complete);
    }
}

static void collect(void)
{
    if (stream.pending == UINT32_MAX) return;
    uint32_t start = lv_tick_get();
    while (tal_semaphore_wait(complete, SEM_WAIT_FOREVER) != OPRT_OK) {}
    read_ahead_stats.wait_ms += lv_tick_elaps(start);
    if (stream.result == 0) stream.tags[stream.pending % SLOTS] = stream.pending;
    else read_ahead_stats.errors++;
    stream.pending = UINT32_MAX;
}

static bool submit(uint32_t index)
{
    stream.tags[index % SLOTS] = UINT32_MAX;
    stream.pending = index;
    if (tal_semaphore_post(request) != OPRT_OK) {
        stream.pending = UINT32_MAX;
        return false;
    }
    read_ahead_stats.submitted++;
    return true;
}

/* Sequential decoding needs only the current block and the next one. */
static bool ensure_block(uint32_t index)
{
    if (stream.tags[index % SLOTS] == index) return true;
    collect();
    if (stream.tags[index % SLOTS] != index) {
        read_ahead_stats.misses++;
        if (!submit(index)) return false;
        collect();
        if (stream.result) return false;
    }
    uint32_t next = index + 1;
    if (next * BLOCK < stream.size && stream.tags[next % SLOTS] != next) submit(next);
    return true;
}

static void *stream_open(lv_fs_drv_t *drv, const char *path, lv_fs_mode_t mode)
{
    (void)drv;
    if (mode != LV_FS_MODE_RD) return NULL;
    TUYA_FILE file = tkl_fopen(path, "rb");
    if (!file || stream.file) return file;
    int32_t size = tkl_fgetsize(path);
    if (size <= BLOCK) return file;
    stream.cache = lv_malloc(BLOCK * SLOTS);
    if (!stream.cache) return file;
    stream.file = file;
    stream.size = (uint32_t)size;
    stream.pos = 0;
    memset(stream.tags, 0xff, sizeof(stream.tags));
    stream.pending = UINT32_MAX;
    submit(0);
    return &stream;
}

static lv_fs_res_t stream_close(lv_fs_drv_t *drv, void *handle)
{
    (void)drv;
    if (handle == &stream) {
        collect();
        handle = stream.file;
        stream.file = NULL;
        lv_free(stream.cache);
        stream.cache = NULL;
    }
    return tkl_fclose(handle) ? LV_FS_RES_FS_ERR : LV_FS_RES_OK;
}

static lv_fs_res_t stream_read(lv_fs_drv_t *drv, void *handle, void *buf, uint32_t size, uint32_t *count)
{
    (void)drv;
    *count = 0;
    if (handle != &stream) {
        if (size > INT32_MAX) return LV_FS_RES_INV_PARAM;
        int n = tkl_fread(buf, size, handle);
        if (n < 0) return LV_FS_RES_FS_ERR;
        *count = (uint32_t)n;
        return LV_FS_RES_OK;
    }
    while (*count < size && stream.pos < stream.size) {
        uint32_t index = stream.pos / BLOCK;
        if (!ensure_block(index)) return LV_FS_RES_FS_ERR;
        uint32_t offset = stream.pos % BLOCK;
        uint32_t n = LV_MIN(size - *count, LV_MIN(BLOCK - offset, stream.size - stream.pos));
        memcpy((uint8_t *)buf + *count, stream.cache + (index % SLOTS) * BLOCK + offset, n);
        stream.pos += n;
        *count += n;
    }
    return LV_FS_RES_OK;
}

static lv_fs_res_t stream_seek(lv_fs_drv_t *drv, void *handle, uint32_t pos, lv_fs_whence_t origin)
{
    (void)drv;
    if (origin != LV_FS_SEEK_SET && origin != LV_FS_SEEK_CUR && origin != LV_FS_SEEK_END)
        return LV_FS_RES_INV_PARAM;
    if (handle != &stream) {
        int base = origin == LV_FS_SEEK_SET ? SEEK_SET : origin == LV_FS_SEEK_CUR ? SEEK_CUR : SEEK_END;
        return tkl_fseek(handle, pos, base) ? LV_FS_RES_FS_ERR : LV_FS_RES_OK;
    }
    uint32_t base = origin == LV_FS_SEEK_SET ? 0 : origin == LV_FS_SEEK_CUR ? stream.pos : stream.size;
    if (pos > UINT32_MAX - base) return LV_FS_RES_INV_PARAM;
    stream.pos = base + pos;
    return LV_FS_RES_OK;
}

static lv_fs_res_t stream_tell(lv_fs_drv_t *drv, void *handle, uint32_t *pos)
{
    (void)drv;
    int64_t off = handle == &stream ? (int64_t)stream.pos : tkl_ftell(handle);
    if (off < 0 || off > UINT32_MAX) return LV_FS_RES_FS_ERR;
    *pos = (uint32_t)off;
    return LV_FS_RES_OK;
}

lv_result_t lv_port_tkl_stream_register(lv_fs_drv_t *drv, char letter)
{
    if (!drv || letter < 'A' || letter > 'Z' || lv_fs_get_drv(letter)) return LV_RESULT_INVALID;
    if (!reader) {
        if (tal_semaphore_create_init(&request, 0, 1) != OPRT_OK) return LV_RESULT_INVALID;
        if (tal_semaphore_create_init(&complete, 0, 1) != OPRT_OK) {
            tal_semaphore_release(request);
            return LV_RESULT_INVALID;
        }
        THREAD_CFG_T cfg = {.stackDepth = 6144, .priority = THREAD_PRIO_4, .thrdname = "lv_read"};
        if (tal_thread_create_and_start(&reader, NULL, NULL, read_worker, NULL, &cfg) != OPRT_OK) {
            tal_semaphore_release(complete);
            tal_semaphore_release(request);
            reader = NULL;
            return LV_RESULT_INVALID;
        }
    }
    lv_fs_drv_init(drv);
    drv->letter = letter;
    drv->open_cb = stream_open;
    drv->close_cb = stream_close;
    drv->read_cb = stream_read;
    drv->seek_cb = stream_seek;
    drv->tell_cb = stream_tell;
    lv_fs_drv_register(drv);
    return LV_RESULT_OK;
}
