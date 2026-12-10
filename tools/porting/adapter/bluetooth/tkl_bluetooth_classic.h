/**
 * @file tkl_bluetooth_classic.h
 * @brief Tuya Kernel Layer Classic Bluetooth (BR/EDR) interface for GAP,
 *        SPP Client, and A2DP Source with SBC encoding.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __TKL_BLUETOOTH_CLASSIC_H__
#define __TKL_BLUETOOTH_CLASSIC_H__

#include "tuya_cloud_types.h"
#include "tuya_error_code.h"

#ifdef __cplusplus
extern "C" {
#endif

/***********************************************************
 ************************macro define************************
 ***********************************************************/
#define TKL_BT_CLASSIC_BDA_LEN      6
#define TKL_BT_CLASSIC_NAME_MAX_LEN 32
#define TKL_BT_CLASSIC_LINK_KEY_LEN 16

/***********************************************************
 ***********************typedef define***********************
 ***********************************************************/
typedef enum {
    TKL_BT_CLASSIC_GAP_DISC_STARTED = 0,
    TKL_BT_CLASSIC_GAP_DISC_STOPPED,
    TKL_BT_CLASSIC_GAP_DISC_RESULT,
    TKL_BT_CLASSIC_GAP_REMOTE_NAME,
    TKL_BT_CLASSIC_GAP_LINK_KEY_REQ,
    TKL_BT_CLASSIC_GAP_LINK_KEY_NOTIF,
    TKL_BT_CLASSIC_GAP_AUTH_CMPL,
} TKL_BT_CLASSIC_GAP_EVT_E;

typedef struct {
    TKL_BT_CLASSIC_GAP_EVT_E type;
    uint8_t                  bda[TKL_BT_CLASSIC_BDA_LEN];
    int8_t                   rssi;
    BOOL_T                   has_rssi;
    uint32_t                 cod;
    char                     name[TKL_BT_CLASSIC_NAME_MAX_LEN + 1];
    uint8_t                  link_key[TKL_BT_CLASSIC_LINK_KEY_LEN];
    int32_t                  status; /* 0 = success */
} TKL_BT_CLASSIC_GAP_EVT_T;

typedef void (*TKL_BT_CLASSIC_GAP_CB_T)(const TKL_BT_CLASSIC_GAP_EVT_T *evt);

typedef enum {
    TKL_BT_CLASSIC_SPP_INIT_EVT = 0,
    TKL_BT_CLASSIC_SPP_DISCOVERY_EVT,
    TKL_BT_CLASSIC_SPP_OPEN_EVT,
    TKL_BT_CLASSIC_SPP_CLOSE_EVT,
    TKL_BT_CLASSIC_SPP_DATA_EVT,
    TKL_BT_CLASSIC_SPP_WRITE_EVT,
} TKL_BT_CLASSIC_SPP_EVT_E;

typedef struct {
    TKL_BT_CLASSIC_SPP_EVT_E type;
    int32_t                  status;
    uint32_t                 handle;
    uint8_t                  scn;
    const uint8_t           *data;
    uint16_t                 len;
} TKL_BT_CLASSIC_SPP_EVT_T;

typedef void (*TKL_BT_CLASSIC_SPP_CB_T)(const TKL_BT_CLASSIC_SPP_EVT_T *evt);

typedef enum {
    TKL_BT_CLASSIC_A2DP_PROF_READY = 0,
    TKL_BT_CLASSIC_A2DP_CODEC_CFG,
    TKL_BT_CLASSIC_A2DP_CONNECTED,
    TKL_BT_CLASSIC_A2DP_DISCONNECTED,
    TKL_BT_CLASSIC_A2DP_AUDIO_STARTED,
    TKL_BT_CLASSIC_A2DP_AUDIO_SUSPENDED,
} TKL_BT_CLASSIC_A2DP_EVT_E;

typedef struct {
    uint32_t sample_rate;  /* e.g. 44100, 48000 */
    uint8_t  channels;     /* 1 or 2 */
    uint8_t  channel_mode; /* 0:mono, 1:dual, 2:stereo, 3:joint_stereo */
    uint8_t  block_len;    /* 4, 8, 12, 16 */
    uint8_t  subbands;     /* 4 or 8 */
    uint8_t  alloc_mode;   /* 0:loudness, 1:snr */
    uint8_t  bitpool;      /* 2..53 */
    uint16_t mtu;          /* max media payload length */
} TKL_BT_CLASSIC_SBC_CFG_T;

typedef struct {
    TKL_BT_CLASSIC_A2DP_EVT_E type;
    uint8_t                   bda[TKL_BT_CLASSIC_BDA_LEN];
    int32_t                   status;
    TKL_BT_CLASSIC_SBC_CFG_T  sbc_cfg;
} TKL_BT_CLASSIC_A2DP_EVT_T;

typedef void (*TKL_BT_CLASSIC_A2DP_SRC_CB_T)(const TKL_BT_CLASSIC_A2DP_EVT_T *evt);

/***********************************************************
 ********************function declaration********************
 ***********************************************************/

/**
 * @brief Initialize Classic Bluetooth (BR/EDR) host stack.
 *
 * @param[in] local_name Local BR/EDR device name (NULL uses default).
 * @param[in] gap_cb     GAP event callback.
 * @return OPRT_OK on success, error code otherwise.
 */
OPERATE_RET tkl_bt_classic_init(const char *local_name, TKL_BT_CLASSIC_GAP_CB_T gap_cb);

/**
 * @brief Deinitialize Classic Bluetooth (BR/EDR) host stack.
 *
 * @return OPRT_OK on success.
 */
OPERATE_RET tkl_bt_classic_deinit(void);

/**
 * @brief Start Classic Bluetooth general inquiry discovery.
 *
 * @param[in] inq_len_units Inquiry duration in 1.28s units (1..48).
 * @return OPRT_OK on success.
 */
OPERATE_RET tkl_bt_classic_start_discovery(uint8_t inq_len_units);

/**
 * @brief Cancel an ongoing Classic Bluetooth inquiry.
 *
 * @return OPRT_OK on success.
 */
OPERATE_RET tkl_bt_classic_cancel_discovery(void);

/**
 * @brief Request the remote friendly name of a Classic Bluetooth peer.
 *
 * @param[in] bda Peer 6-byte Bluetooth device address.
 * @return OPRT_OK on success.
 */
OPERATE_RET tkl_bt_classic_read_remote_name(const uint8_t bda[TKL_BT_CLASSIC_BDA_LEN]);

/**
 * @brief Reply to a GAP link key request event.
 *
 * @param[in] bda      Peer 6-byte address.
 * @param[in] found    TRUE if a stored link key is provided, FALSE otherwise.
 * @param[in] link_key 16-byte link key (ignored when found is FALSE).
 * @return OPRT_OK on success.
 */
OPERATE_RET tkl_bt_classic_linkkey_reply(const uint8_t bda[TKL_BT_CLASSIC_BDA_LEN],
                                         BOOL_T        found,
                                         const uint8_t link_key[TKL_BT_CLASSIC_LINK_KEY_LEN]);

/**
 * @brief Configure automatic sniff mode policy for an ACL peer.
 *
 * @param[in] bda      Peer 6-byte address.
 * @param[in] idle_sec Idle seconds before entering sniff (0 disables auto-sniff).
 * @return OPRT_OK on success.
 */
OPERATE_RET tkl_bt_classic_set_auto_sniff(const uint8_t bda[TKL_BT_CLASSIC_BDA_LEN],
                                          uint32_t      idle_sec);

/* ---- SPP Client API ---- */

OPERATE_RET tkl_bt_classic_spp_init(TKL_BT_CLASSIC_SPP_CB_T spp_cb);
OPERATE_RET tkl_bt_classic_spp_deinit(void);
OPERATE_RET tkl_bt_classic_spp_discover(const uint8_t bda[TKL_BT_CLASSIC_BDA_LEN]);
OPERATE_RET tkl_bt_classic_spp_connect(const uint8_t bda[TKL_BT_CLASSIC_BDA_LEN], uint8_t scn);
OPERATE_RET tkl_bt_classic_spp_disconnect(uint32_t handle);
OPERATE_RET tkl_bt_classic_spp_write(uint32_t handle, const uint8_t *data, uint16_t len);

/* ---- A2DP Source + SBC Encoder API ---- */

OPERATE_RET tkl_bt_classic_a2dp_src_init(TKL_BT_CLASSIC_A2DP_SRC_CB_T a2dp_cb);
OPERATE_RET tkl_bt_classic_a2dp_src_deinit(void);
OPERATE_RET tkl_bt_classic_a2dp_src_connect(const uint8_t bda[TKL_BT_CLASSIC_BDA_LEN]);
OPERATE_RET tkl_bt_classic_a2dp_src_disconnect(const uint8_t bda[TKL_BT_CLASSIC_BDA_LEN]);
OPERATE_RET tkl_bt_classic_a2dp_src_start(void);
OPERATE_RET tkl_bt_classic_a2dp_src_suspend(void);
OPERATE_RET tkl_bt_classic_a2dp_src_write_sbc(uint8_t frame_count, const uint8_t *data, uint16_t len);

OPERATE_RET tkl_bt_classic_sbc_configure(const TKL_BT_CLASSIC_SBC_CFG_T *cfg, uint32_t *out_pcm_samples);
int32_t     tkl_bt_classic_sbc_encode(const int16_t *pcm_in, uint8_t *sbc_out, uint32_t out_max_len);
void        tkl_bt_classic_sbc_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* __TKL_BLUETOOTH_CLASSIC_H__ */
