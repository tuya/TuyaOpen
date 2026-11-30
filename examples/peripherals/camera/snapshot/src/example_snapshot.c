/** @file example_snapshot.c
 * @brief Capture the latest YUV image as JPEG without exposing PSRAM pointers.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */
#include "tal_api.h"
#include "tkl_output.h"
#include "board_com_api.h"
#include "tdl_camera_manage.h"
#include "crc32i.h"

static void __snapshot_task(void *arg)
{
    TDL_CAMERA_HANDLE_T          camera;
    TDL_CAMERA_CFG_T             cfg       = {0};
    const TDL_CAMERA_PHOTO_CFG_T photo_cfg = {.quality = SNAPSHOT_QUALITY};
    (void)arg;
    tal_log_init(TAL_LOG_LEVEL_DEBUG, 4096, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    if (board_register_hardware() != OPRT_OK) {
        return;
    }
    camera      = tdl_camera_find_dev(CAMERA_NAME);
    cfg.width   = SNAPSHOT_WIDTH;
    cfg.height  = SNAPSHOT_HEIGHT;
    cfg.fps     = SNAPSHOT_FPS;
    cfg.out_fmt = TDL_CAMERA_FMT_YUV422;
    if (tdl_camera_dev_open(camera, &cfg) != OPRT_OK) {
        return;
    }
    for (uint32_t attempt = 0U; attempt < 10U; ++attempt) {
        TDL_CAMERA_FRAME_HANDLE_T photo = NULL;
        uint32_t                  start = tal_system_get_millisecond();
        OPERATE_RET               rt    = tdl_camera_take_photo(camera, &photo_cfg, &photo);
        if (rt == OPRT_OK) {
            TDL_CAMERA_FRAME_INFO_T info;
            uint8_t                 block[256];
            uint32_t                crc = hash_crc32i_init();
            tdl_camera_frame_get_info(photo, &info);
            for (uint32_t offset = 0U; offset < info.data_len;) {
                uint32_t len = info.data_len - offset;
                if (len > sizeof(block)) {
                    len = sizeof(block);
                }
                rt = tdl_camera_frame_read(photo, offset, block, len);
                if (rt != OPRT_OK) {
                    break;
                }
                crc = hash_crc32i_update(crc, block, len);
                offset += len;
            }
            PR_NOTICE("snapshot rt=%d size=%u crc=%08X elapsed=%ums", rt, (unsigned)info.data_len,
                      (unsigned)hash_crc32i_finish(crc), (unsigned)(tal_system_get_millisecond() - start));
            tdl_camera_frame_release(photo);
        } else {
            PR_NOTICE("snapshot unavailable rt=%d", rt);
        }
        /* Test pacing only: take_photo itself never waits for a new frame. */
        tal_system_sleep(1000);
    }
    tdl_camera_dev_close(camera);
}

void tuya_app_main(void)
{
    THREAD_HANDLE task = NULL;
    THREAD_CFG_T  cfg  = {.stackDepth = 8192, .priority = THREAD_PRIO_1, .thrdname = "snapshot"};
    tal_thread_create_and_start(&task, NULL, NULL, __snapshot_task, NULL, &cfg);
}
