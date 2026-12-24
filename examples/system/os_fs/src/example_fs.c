/* Standalone TKL filesystem smoke test. Never format storage on mount failure. */
#include "tal_api.h"
#include "tkl_fs.h"
#include "tkl_output.h"
#include "board_com_api.h"
#include <stdio.h>
#include <string.h>

#define EXT_PATH "/extflash"
#define SD_PATH  "/sdcard"
static THREAD_HANDLE worker;

/* Debugger-visible checkpoint for targets without a serial console. */
enum { FS_START, FS_BOARD_ERROR, FS_MOUNT_ERROR, FS_MOUNTED, FS_FAILED, FS_PASSED, FS_PREPARED };
static volatile uint32_t fs_test_result;
#if defined(EXAMPLE_FS_GD32_NOR_PROBE) && EXAMPLE_FS_GD32_NOR_PROBE
void example_fs_probe_nor(void);
#endif

static int list_root(const char *root)
{
    TUYA_DIR dir;
    TUYA_FILEINFO entry;
    if (tkl_dir_open(root, &dir)) return -1;
    while (!tkl_dir_read(dir, &entry)) {
        const char *name;
        BOOL_T is_dir;
        if (tkl_dir_name(entry, &name) || tkl_dir_is_directory(entry, &is_dir)) {
            tkl_dir_close(dir);
            return -1;
        }
        PR_NOTICE("%s/%s%s", root, name, is_dir ? "/" : "");
    }
    return tkl_dir_close(dir);
}

#if defined(EXAMPLE_FS_WRITE) && EXAMPLE_FS_WRITE
#if !defined(EXAMPLE_FS_VERIFY) || !EXAMPLE_FS_VERIFY
static int write_pattern(const char *path)
{
    uint8_t buf[257];
    TUYA_FILE f = tkl_fopen(path, "wb");
    if (!f) return -1;
    for (unsigned i = 0; i < 64; ++i) {
        memset(buf, i, sizeof(buf));
        if (tkl_fwrite(buf, sizeof(buf), f) != sizeof(buf)) goto fail;
    }
    if (tkl_fsync(tkl_fileno(f))) goto fail;
    if (tkl_fclose(f)) return -1;
    f = tkl_fopen(path, "ab");
    if (!f) return -1;
    if (tkl_fwrite("end", 3, f) != 3) goto fail;
    return tkl_fclose(f);
fail:
    tkl_fclose(f);
    return -1;
}
#endif

static int verify_pattern(const char *path)
{
    uint8_t buf[257];
    if (tkl_fgetsize(path) != 64 * sizeof(buf) + 3) return -1;
    TUYA_FILE f = tkl_fopen(path, "rb");
    if (!f) return -1;
    if (tkl_fseek(f, -3, SEEK_END) || tkl_ftell(f) != 64 * sizeof(buf) ||
        tkl_fread(buf, 3, f) != 3 || memcmp(buf, "end", 3) || tkl_fseek(f, 0, SEEK_SET)) goto fail;
    for (unsigned i = 0; i < 64; ++i) {
        if (tkl_fread(buf, sizeof(buf), f) != sizeof(buf)) goto fail;
        for (unsigned j = 0; j < sizeof(buf); ++j) {
            if (buf[j] != i) goto fail;
        }
    }
    return tkl_fclose(f);
fail:
    tkl_fclose(f);
    return -1;
}

static int check_tree(const char *root)
{
    char tree[64], sub[80], file[96], renamed[96];
    snprintf(tree, sizeof(tree), "%s/tkl_fs_test", root);
    snprintf(sub, sizeof(sub), "%s/a/b", tree);
    snprintf(file, sizeof(file), "%s/test.bin", sub);
    snprintf(renamed, sizeof(renamed), "%s/done.bin", sub);
    BOOL_T exists;
#if !defined(EXAMPLE_FS_VERIFY) || !EXAMPLE_FS_VERIFY
    /* Never reuse an existing directory when preparing the test. */
    if (tkl_fs_mkdir(tree)) return -1;
    if (tkl_fs_mkdir_r(sub) || write_pattern(file) || verify_pattern(file) ||
        tkl_fs_rename(file, renamed)) return -1;
#endif
    if (tkl_fs_is_exist(file, &exists) || exists || list_root(sub) || verify_pattern(renamed)) return -1;
#if defined(EXAMPLE_FS_PREPARE) && EXAMPLE_FS_PREPARE
    return 0;
#else
    /* Only remove the known file and empty directories, never unrelated entries. */
    char parent[80];
    snprintf(parent, sizeof(parent), "%s/a", tree);
    if (tkl_fs_remove(renamed) || tkl_fs_remove(sub) || tkl_fs_remove(parent) ||
        tkl_fs_remove(tree) || tkl_fs_is_exist(tree, &exists) || exists) return -1;
    return 0;
#endif
}
#endif

static int check_volume(const char *root)
{
    int rc = list_root(root);
#if defined(EXAMPLE_FS_WRITE) && EXAMPLE_FS_WRITE
    if (!rc) rc = check_tree(root);
#endif
    PR_NOTICE("FS %s %s", root, rc ? "FAIL" : "PASS");
    return rc;
}

static void run(void *arg)
{
    (void)arg;
    tal_log_init(TAL_LOG_LEVEL_DEBUG, 1024, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    if (board_register_hardware() != OPRT_OK) {
        fs_test_result = FS_BOARD_ERROR;
        PR_ERR("Board initialization failed");
    } else if (tkl_fs_mount(EXT_PATH, DEV_EXT_FLASH)) {
        fs_test_result = FS_MOUNT_ERROR;
        PR_ERR("Cannot mount " EXT_PATH ". Check JEDEC ID and LittleFS image. No format attempted.");
#if defined(EXAMPLE_FS_GD32_NOR_PROBE) && EXAMPLE_FS_GD32_NOR_PROBE
        example_fs_probe_nor();
#endif
    } else {
        fs_test_result = FS_MOUNTED;
        int rc = check_volume(EXT_PATH);
#if defined(EXAMPLE_FS_SD) && EXAMPLE_FS_SD
        if (tkl_fs_mount(SD_PATH, DEV_SDCARD)) rc = -1;
        else {
            rc |= check_volume(SD_PATH);
            rc |= list_root(EXT_PATH);
            rc |= tkl_fs_unmount(SD_PATH);
        }
#endif
        rc |= tkl_fs_unmount(EXT_PATH);
#if defined(EXAMPLE_FS_PREPARE) && EXAMPLE_FS_PREPARE
        fs_test_result = rc ? FS_FAILED : FS_PREPARED;
        PR_NOTICE("TKL FS result %s", rc ? "FAIL" : "PREPARED");
#else
        fs_test_result = rc ? FS_FAILED : FS_PASSED;
        PR_NOTICE("TKL FS result %s", rc ? "FAIL" : "PASS");
#endif
    }
    tal_thread_delete(worker);
}

void tuya_app_main(void)
{
    OPERATE_RET rt;
    THREAD_CFG_T cfg = {.stackDepth = 12288, .priority = THREAD_PRIO_1, .thrdname = "fs_test"};
    TUYA_CALL_ERR_LOG(tal_thread_create_and_start(&worker, NULL, NULL, run, NULL, &cfg));
}
