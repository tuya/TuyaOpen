/**
 * @file app_bt_speaker.h
 * @brief Classic Bluetooth (A2DP Source) speaker manager for your_chat_bot.
 *
 * Routes chatbot PCM playback to a connected Bluetooth speaker via TDL audio
 * external output registration and exposes scan/connect controls to WeChat UI.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __APP_BT_SPEAKER_H__
#define __APP_BT_SPEAKER_H__

#include "tuya_cloud_types.h"
#include "tuya_error_code.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_BT_SPK_MAX_DEVICES 16
#define APP_BT_SPK_MAX_BONDS   8
#define APP_BT_SPK_NAME_LEN    32

typedef enum {
    APP_BT_SPK_STATE_IDLE = 0,
    APP_BT_SPK_STATE_CONNECTING,
    APP_BT_SPK_STATE_CONNECTED,
    APP_BT_SPK_STATE_FAILED,
} APP_BT_SPK_STATE_E;

typedef struct {
    uint8_t bda[6];
    char    name[APP_BT_SPK_NAME_LEN + 1];
    BOOL_T  is_bonded;
    BOOL_T  is_connected;
} APP_BT_SPK_DEV_T;

typedef struct {
    APP_BT_SPK_STATE_E state;
    BOOL_T             streaming;
    BOOL_T             scanning;
    uint8_t            peer_bda[6];
    char               peer_name[APP_BT_SPK_NAME_LEN + 1];
    uint32_t           sample_rate;
    uint8_t            channels;
} APP_BT_SPK_STATUS_T;

/**
 * @brief Initialize Bluetooth speaker module and register TDL audio + UI hooks.
 *
 * @return OPRT_OK on success.
 */
OPERATE_RET app_bt_speaker_init(void);

/**
 * @brief Deinitialize Bluetooth speaker module and unregister hooks.
 *
 * @return OPRT_OK on success.
 */
OPERATE_RET app_bt_speaker_deinit(void);

void        app_bt_speaker_scan_start(void);
void        app_bt_speaker_scan_stop(void);
OPERATE_RET app_bt_speaker_connect(const uint8_t bda[6], const char *name);
OPERATE_RET app_bt_speaker_disconnect(void);
uint16_t    app_bt_speaker_get_devices(APP_BT_SPK_DEV_T *out, uint16_t max_count);
void        app_bt_speaker_get_status(APP_BT_SPK_STATUS_T *out);
void        app_bt_speaker_set_volume(uint8_t vol_0_100);

#ifdef __cplusplus
}
#endif

#endif /* __APP_BT_SPEAKER_H__ */
