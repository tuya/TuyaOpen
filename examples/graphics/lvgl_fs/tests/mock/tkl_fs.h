/* Host-only TKL subset. Resolve the sample volume under the test working directory. */
#pragma once
#include <assert.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

typedef bool BOOL_T;
typedef FILE *TUYA_FILE;
typedef DIR *TUYA_DIR;
typedef struct dirent *TUYA_FILEINFO;

static inline const char *local_path(const char *path)
{
    assert(strncmp(path, "/extflash/", 10) == 0);
    return path + 10;
}

static inline int tkl_dir_open(const char *path, TUYA_DIR *dir)
{
    *dir = opendir(local_path(path));
    return *dir ? 0 : -1;
}

static inline int tkl_dir_read(TUYA_DIR dir, TUYA_FILEINFO *info)
{
    *info = readdir(dir);
    return *info ? 0 : -1;
}

static inline int tkl_dir_is_directory(TUYA_FILEINFO info, BOOL_T *is_dir)
{
    struct stat st;
    char path[300];
    snprintf(path, sizeof(path), "animations/%s", info->d_name);
    if (stat(path, &st)) return -1;
    *is_dir = S_ISDIR(st.st_mode);
    return 0;
}

static inline int tkl_dir_name(TUYA_FILEINFO info, const char **name)
{
    *name = info->d_name;
    return 0;
}

#define tkl_dir_close closedir
#define tkl_fopen(path, mode) fopen(local_path(path), mode)
#define tkl_fread(buf, n, file) fread(buf, 1, n, file)
#define tkl_fclose fclose
