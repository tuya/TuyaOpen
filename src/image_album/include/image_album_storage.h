/**
 * @file image_album_storage.h
 * @brief Image Album Storage Backend Interface
 *
 * Defines the abstract storage backend interface for the image album component.
 * Built-in backends include memory and filesystem storage. Third-party backends
 * can be implemented by filling in this interface and registering via
 * image_album_register_storage().
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 */

#ifndef __IMAGE_ALBUM_STORAGE_H__
#define __IMAGE_ALBUM_STORAGE_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "tuya_cloud_types.h"

/***********************************************************
************************macro define************************
***********************************************************/
#define ALBUM_STORAGE_ENTRY_MAX_COUNT  4

/***********************************************************
***********************typedef define***********************
***********************************************************/
/**
 * @brief Storage instance identifiers and selection masks.
 *
 * Bits 0 through 7 are reserved for built-in backends.
 * Bits 8 through 31 are available for application-defined instances.
 * IMAGE_ALBUM_STORAGE_TP_CUSTOM names the first available bit (bit 8).
 *
 * Assign each registered instance one unique bit, even when instances share
 * an implementation. Combine bits with | in storage_mask or recover_tp to
 * select multiple instances. ALBUM_STORAGE_ENTRY_MAX_COUNT limits the total
 * number of registered instances.
 */
typedef uint32_t IMAGE_ALBUM_STORAGE_TP_E;
#define IMAGE_ALBUM_STORAGE_TP_MEMORY       (BIT(0))
#define IMAGE_ALBUM_STORAGE_TP_SD           (BIT(1))
#define IMAGE_ALBUM_STORAGE_TP_CUSTOM       (BIT(8))

/**
 * @brief Select all registered instances, including application-defined ones.
 */
#define IMAGE_ALBUM_STORAGE_TP_ALL          0xFFFFFFFF

/**
 * @brief Recovered item descriptor returned by @ref recover callback
 */
typedef struct {
    const char *filename;
    size_t      file_size;
    void       *path;
} ALBUM_STORAGE_RECOVER_ITEM_T;

/**
 * @brief Per-item callback for storage recovery
 * @param[in] item Recovered item (path ownership transfers to caller on OPRT_OK)
 * @param[in] user_data Opaque context
 * @return OPRT_OK to continue iteration, error to stop
 */
typedef OPERATE_RET (*ALBUM_STORAGE_RECOVER_CB)(const ALBUM_STORAGE_RECOVER_ITEM_T *item, void *user_data);

/**
 * @brief Storage backend operations interface
 *
 * Each storage backend (memory, filesystem, etc.) implements this interface.
 * The album core dispatches storage operations through these function pointers.
 * Set @ref type to the matching @ref IMAGE_ALBUM_STORAGE_TP_* for @ref album_storage_init mask.
 */
typedef struct {
    /** Unique single-bit identifier for this storage instance. */
    IMAGE_ALBUM_STORAGE_TP_E type;

    /**
     * @brief Initialize backend
     * @param[in] cfg Album configuration (backend extracts relevant fields)
     * @param[out] handle Output backend context handle
     * @return OPRT_OK on success
     */
    OPERATE_RET (*init)(char *album_name, void **handle);

    /**
     * @brief Deinitialize backend and free all resources
     * @param[in] handle Backend context handle
     * @return none
     */
    void (*deinit)(void *handle);

    /**
     * @brief Save picture data to this backend
     * @param[in] handle Backend context handle
     * @param[in] filename Picture filename as unique key
     * @param[in] data Picture data bytes
     * @param[in] size Data size in bytes
     * @param[out] path path of the picture
     * @return OPRT_OK on success
     */
    OPERATE_RET (*save)(void *handle, const char *filename,
                        const uint8_t *data, size_t size,\
                        void **path);

    /**
     * @brief Read picture data from this backend
     * @param[in] handle Backend context handle
     * @param[in] path path of the picture
     * @param[in] size expected size 
     * @param[out] buf Buffer to store picture data
     * @return OPRT_OK on success
     */
    OPERATE_RET (*read)(void *handle, void *path, size_t size, uint8_t *buf);

    /**
     * @brief Remove picture data from this backend
     * @param[in] path Consumed on success. On failure keep it valid for reads and retries.
     * @param[in] handle Backend context handle
     * @return OPRT_OK on success
     */
    OPERATE_RET (*remove)(void *handle, void *path);

    /**
     * @brief Recover previously stored items from this backend
     * @param[in] handle Backend context handle
     * @param[in] cb Per-item callback; path ownership transfers on OPRT_OK return
     * @param[in] user_data Opaque context passed to @a cb
     * @return OPRT_OK on success (including no items to recover)
     * @note Optional; NULL means this backend does not support recovery.
     */
    OPERATE_RET (*recover)(void *handle, ALBUM_STORAGE_RECOVER_CB cb, void *user_data);
} IMAGE_ALBUM_STORAGE_INTFS_T;

/***********************************************************
********************function declaration********************
***********************************************************/
/** Register the built-in memory backend early. Enabled built-ins otherwise register at first use. */
OPERATE_RET image_album_storage_mem_register(void);

/**
 * @brief Register filesystem storage at <root_path>/<album_name> during serial startup.
 * @param[in] type Unique application bit (8..31), or IMAGE_ALBUM_STORAGE_TP_SD for legacy SD.
 * @param[in] root_path Absolute, already mounted root, copied on registration. NULL defaults to /sdcard.
 * The legacy SD instance mounts /sdcard and retains its RAM fallback. Application instances
 * return file errors directly. Each root must be distinct. Enable ENABLE_IMAGE_ALBUM_STORAGE_FS.
 */
OPERATE_RET image_album_storage_fs_register(IMAGE_ALBUM_STORAGE_TP_E type, const char *root_path);

/**
 * @brief Register an application-defined storage instance during serial startup.
 *
 * @param[in] intfs Interface copied on success. Supply init and one bit from bits 8 through 31.
 * @retval OPRT_OK Registered successfully.
 * @retval OPRT_INVALID_PARM Missing interface or init callback, reserved bit or invalid identifier.
 * @retval OPRT_INIT_MORE_THAN_ONCE The identifier is already registered.
 * @retval OPRT_EXCEED_UPPER_LIMIT All slots are in use or reserved for enabled built-ins.
 */
OPERATE_RET image_album_register_storage(const IMAGE_ALBUM_STORAGE_INTFS_T *intfs);

#ifdef __cplusplus
}
#endif

#endif /* __IMAGE_ALBUM_STORAGE_H__ */
