/**
 * @file app_bt_speaker.c
 * @brief Classic Bluetooth GAP discovery + A2DP Source speaker module built on
 *        TKL Classic BT, TDL audio external output routing, and AI UI callbacks.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "app_bt_speaker.h"

#include <stdio.h>
#include <string.h>

#include "tal_api.h"
#include "tal_kv.h"
#include "tkl_bluetooth_classic.h"
#include "tdl_audio_manage.h"

#if defined(ENABLE_COMP_AI_DISPLAY) && (ENABLE_COMP_AI_DISPLAY == 1)
#include "ai_ui_manage.h"
#endif

#define SPK_BONDS_KV_KEY        "bt_spk_v1"
#define SPK_BONDS_MAGIC         0x53504B31u /* "SPK1" */
#define SPK_INQ_LEN_UNITS       6           /* ~7.7s */
#define SPK_CONNECT_TIMEOUT_MS  20000

/* 64 KB PCM ring buffer (~2.0s of 16 kHz 16-bit mono PCM) */
#define SPK_PCM_RING_SIZE       (64 * 1024)
#define SPK_PCM_HIGH_WATER      (8 * 1024)  /* ~256ms backpressure threshold */
#define SPK_INPUT_RATE          16000u
#define SPK_MAX_SBC_FRAMES_PKT  6
#define SPK_PKT_BUF_SIZE        768

typedef struct {
    uint8_t bda[6];
    uint8_t has_key;
    uint8_t reserved;
    uint8_t link_key[16];
    char    name[APP_BT_SPK_NAME_LEN + 1];
} SPK_BOND_REC_T;

typedef struct {
    uint32_t       magic;
    uint8_t        count;
    uint8_t        reserved[3];
    SPK_BOND_REC_T entries[APP_BT_SPK_MAX_BONDS];
} SPK_BONDS_STORE_T;

typedef struct {
    uint8_t  bda[6];
    char     name[APP_BT_SPK_NAME_LEN + 1];
    uint32_t last_seen_ms;
    BOOL_T   name_requested;
} SPK_SCAN_ENTRY_T;

static MUTEX_HANDLE       s_lock = NULL;
static MUTEX_HANDLE       s_pcm_lock = NULL;
static THREAD_HANDLE      s_worker = NULL;
static THREAD_HANDLE      s_audio_thrd = NULL;
static volatile BOOL_T    s_running = FALSE;

static SPK_SCAN_ENTRY_T   s_devs[APP_BT_SPK_MAX_DEVICES];
static uint16_t           s_dev_count = 0;
static SPK_BONDS_STORE_T  s_bonds;

static APP_BT_SPK_STATE_E s_state = APP_BT_SPK_STATE_IDLE;
static uint8_t            s_peer_bda[6];
static char               s_peer_name[APP_BT_SPK_NAME_LEN + 1];
static uint32_t           s_state_ts_ms = 0;

static BOOL_T             s_bt_stack_started = FALSE;
static BOOL_T             s_streaming = FALSE;
static BOOL_T             s_scan_wanted = FALSE;
static BOOL_T             s_discovering = FALSE;
static uint32_t           s_inq_start_ms = 0;
static uint32_t           s_inq_stop_ms = 0;
static uint32_t           s_last_name_req_ms = 0;

static BOOL_T             s_pending_connect = FALSE;
static BOOL_T             s_pending_save_bonds = FALSE;

/* Negotiated A2DP SBC parameters */
static BOOL_T             s_sbc_ready = FALSE;
static uint32_t           s_sbc_rate = 44100;
static uint8_t            s_sbc_channels = 2;
static uint32_t           s_sbc_frame_samples = 128;
static uint16_t           s_a2dp_mtu = 672;
static uint8_t            s_volume = 80;

/* Ring buffer for incoming 16kHz 16-bit mono PCM */
static uint8_t           *s_pcm_ring = NULL;
static uint32_t           s_pcm_head = 0;
static uint32_t           s_pcm_tail = 0;
static uint32_t           s_pcm_count = 0;
static uint32_t           s_last_pcm_ms = 0;

static void __fmt_addr(const uint8_t bda[6], char *buf, size_t len)
{
    snprintf(buf, len, "%02X:%02X:%02X:%02X:%02X:%02X",
             bda[5], bda[4], bda[3], bda[2], bda[1], bda[0]);
}

static int __find_bond_locked(const uint8_t bda[6])
{
    for (uint8_t i = 0; i < s_bonds.count && i < APP_BT_SPK_MAX_BONDS; i++) {
        if (memcmp(s_bonds.entries[i].bda, bda, 6) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static void __upsert_bond_locked(const uint8_t bda[6], const char *name, const uint8_t *link_key)
{
    int idx = __find_bond_locked(bda);
    if (idx < 0) {
        if (s_bonds.count < APP_BT_SPK_MAX_BONDS) {
            idx = (int)s_bonds.count++;
        } else {
            memmove(&s_bonds.entries[0], &s_bonds.entries[1],
                    sizeof(SPK_BOND_REC_T) * (APP_BT_SPK_MAX_BONDS - 1));
            idx = APP_BT_SPK_MAX_BONDS - 1;
        }
        memset(&s_bonds.entries[idx], 0, sizeof(SPK_BOND_REC_T));
        memcpy(s_bonds.entries[idx].bda, bda, 6);
    }
    if (name != NULL && name[0] != '\0') {
        snprintf(s_bonds.entries[idx].name, sizeof(s_bonds.entries[idx].name), "%s", name);
    }
    if (link_key != NULL) {
        memcpy(s_bonds.entries[idx].link_key, link_key, 16);
        s_bonds.entries[idx].has_key = 1;
    }
    s_pending_save_bonds = TRUE;
}

static void __load_bonds(void)
{
    memset(&s_bonds, 0, sizeof(s_bonds));
    s_bonds.magic = SPK_BONDS_MAGIC;

    uint8_t *buf = NULL;
    size_t len = 0;
    if (tal_kv_get(SPK_BONDS_KV_KEY, &buf, &len) == OPRT_OK && buf != NULL) {
        if (len == sizeof(SPK_BONDS_STORE_T)) {
            SPK_BONDS_STORE_T *st = (SPK_BONDS_STORE_T *)buf;
            if (st->magic == SPK_BONDS_MAGIC && st->count <= APP_BT_SPK_MAX_BONDS) {
                memcpy(&s_bonds, st, sizeof(s_bonds));
                PR_DEBUG("[bt_spk] loaded %u saved speaker(s)", (unsigned)s_bonds.count);
            }
        }
        tal_kv_free(buf);
    }
}

static void __save_bonds_now(void)
{
    SPK_BONDS_STORE_T copy;
    tal_mutex_lock(s_lock);
    copy = s_bonds;
    s_pending_save_bonds = FALSE;
    tal_mutex_unlock(s_lock);

    tal_kv_set(SPK_BONDS_KV_KEY, (const uint8_t *)&copy, sizeof(copy));
}

static int __find_or_alloc_dev_locked(const uint8_t bda[6])
{
    for (uint16_t i = 0; i < s_dev_count; i++) {
        if (memcmp(s_devs[i].bda, bda, 6) == 0) {
            return (int)i;
        }
    }
    if (s_dev_count < APP_BT_SPK_MAX_DEVICES) {
        int idx = (int)s_dev_count++;
        memset(&s_devs[idx], 0, sizeof(SPK_SCAN_ENTRY_T));
        memcpy(s_devs[idx].bda, bda, 6);
        int bidx = __find_bond_locked(bda);
        if (bidx >= 0 && s_bonds.entries[bidx].name[0] != '\0') {
            snprintf(s_devs[idx].name, sizeof(s_devs[idx].name), "%s", s_bonds.entries[bidx].name);
        }
        return idx;
    }
    return -1;
}

static void __pcm_flush(void)
{
    if (s_pcm_lock == NULL) {
        return;
    }
    tal_mutex_lock(s_pcm_lock);
    s_pcm_head = 0;
    s_pcm_tail = 0;
    s_pcm_count = 0;
    tal_mutex_unlock(s_pcm_lock);
}

static void __a2dp_evt_cb(const TKL_BT_CLASSIC_A2DP_EVT_T *evt)
{
    if (evt == NULL) {
        return;
    }

    switch (evt->type) {
    case TKL_BT_CLASSIC_A2DP_CODEC_CFG: {
        uint32_t pcm_samples = 128;
        tal_mutex_lock(s_pcm_lock);
        if (tkl_bt_classic_sbc_configure(&evt->sbc_cfg, &pcm_samples) == OPRT_OK) {
            s_sbc_rate = (evt->sbc_cfg.sample_rate != 0) ? evt->sbc_cfg.sample_rate : 44100u;
            s_sbc_channels = (evt->sbc_cfg.channels == 1) ? 1 : 2;
            s_sbc_frame_samples = pcm_samples;
            s_a2dp_mtu = (evt->sbc_cfg.mtu >= 128 && evt->sbc_cfg.mtu <= SPK_PKT_BUF_SIZE)
                             ? evt->sbc_cfg.mtu
                             : 672u;
            s_sbc_ready = TRUE;
        }
        tal_mutex_unlock(s_pcm_lock);
        PR_DEBUG("[bt_spk] SBC cfg: rate=%lu ch=%u bitpool=%u mtu=%u",
                 (unsigned long)s_sbc_rate, (unsigned)s_sbc_channels,
                 (unsigned)evt->sbc_cfg.bitpool, (unsigned)s_a2dp_mtu);
        break;
    }

    case TKL_BT_CLASSIC_A2DP_CONNECTED: {
        char addr_str[20];
        __fmt_addr(evt->bda, addr_str, sizeof(addr_str));
        PR_NOTICE("[bt_spk] A2DP connected: %s", addr_str);

        tal_mutex_lock(s_lock);
        memcpy(s_peer_bda, evt->bda, 6);
        s_state = APP_BT_SPK_STATE_CONNECTED;
        s_state_ts_ms = (uint32_t)tal_system_get_millisecond();
        s_scan_wanted = FALSE;
        __upsert_bond_locked(s_peer_bda, s_peer_name, NULL);
        tal_mutex_unlock(s_lock);

        __pcm_flush();
        /* Disable automatic sniff mode so idle gaps between utterances do not stall L2CAP. */
        tkl_bt_classic_set_auto_sniff(evt->bda, 0);
        tkl_bt_classic_a2dp_src_start();
        break;
    }

    case TKL_BT_CLASSIC_A2DP_DISCONNECTED:
        PR_NOTICE("[bt_spk] A2DP disconnected");
        tal_mutex_lock(s_lock);
        s_streaming = FALSE;
        s_state = (s_state == APP_BT_SPK_STATE_CONNECTING)
                      ? APP_BT_SPK_STATE_FAILED
                      : APP_BT_SPK_STATE_IDLE;
        s_state_ts_ms = (uint32_t)tal_system_get_millisecond();
        tal_mutex_unlock(s_lock);
        __pcm_flush();
        break;

    case TKL_BT_CLASSIC_A2DP_AUDIO_STARTED:
        tal_mutex_lock(s_lock);
        s_streaming = TRUE;
        tal_mutex_unlock(s_lock);
        break;

    case TKL_BT_CLASSIC_A2DP_AUDIO_SUSPENDED:
        tal_mutex_lock(s_lock);
        s_streaming = FALSE;
        tal_mutex_unlock(s_lock);
        break;

    default:
        break;
    }
}

static void __gap_evt_cb(const TKL_BT_CLASSIC_GAP_EVT_T *evt)
{
    if (evt == NULL) {
        return;
    }

    switch (evt->type) {
    case TKL_BT_CLASSIC_GAP_DISC_STARTED:
        tal_mutex_lock(s_lock);
        s_discovering = TRUE;
        tal_mutex_unlock(s_lock);
        break;

    case TKL_BT_CLASSIC_GAP_DISC_STOPPED:
        tal_mutex_lock(s_lock);
        s_discovering = FALSE;
        s_inq_stop_ms = (uint32_t)tal_system_get_millisecond();
        tal_mutex_unlock(s_lock);
        break;

    case TKL_BT_CLASSIC_GAP_DISC_RESULT:
        tal_mutex_lock(s_lock);
        {
            int idx = __find_or_alloc_dev_locked(evt->bda);
            if (idx >= 0) {
                s_devs[idx].last_seen_ms = (uint32_t)tal_system_get_millisecond();
                if (evt->name[0] != '\0') {
                    snprintf(s_devs[idx].name, sizeof(s_devs[idx].name), "%s", evt->name);
                }
            }
        }
        tal_mutex_unlock(s_lock);
        break;

    case TKL_BT_CLASSIC_GAP_REMOTE_NAME:
        if (evt->name[0] != '\0') {
            tal_mutex_lock(s_lock);
            int idx = __find_or_alloc_dev_locked(evt->bda);
            if (idx >= 0) {
                snprintf(s_devs[idx].name, sizeof(s_devs[idx].name), "%s", evt->name);
            }
            tal_mutex_unlock(s_lock);
        }
        break;

    case TKL_BT_CLASSIC_GAP_LINK_KEY_REQ: {
        uint8_t key[16] = {0};
        BOOL_T found = FALSE;
        tal_mutex_lock(s_lock);
        int idx = __find_bond_locked(evt->bda);
        if (idx >= 0 && s_bonds.entries[idx].has_key) {
            memcpy(key, s_bonds.entries[idx].link_key, 16);
            found = TRUE;
        }
        tal_mutex_unlock(s_lock);
        tkl_bt_classic_linkkey_reply(evt->bda, found, key);
        break;
    }

    case TKL_BT_CLASSIC_GAP_LINK_KEY_NOTIF:
        tal_mutex_lock(s_lock);
        __upsert_bond_locked(evt->bda,
                             (memcmp(s_peer_bda, evt->bda, 6) == 0) ? s_peer_name : NULL,
                             evt->link_key);
        tal_mutex_unlock(s_lock);
        break;

    case TKL_BT_CLASSIC_GAP_AUTH_CMPL:
        if (evt->status != 0) {
            tal_mutex_lock(s_lock);
            int idx = __find_bond_locked(evt->bda);
            if (idx >= 0) {
                s_bonds.entries[idx].has_key = 0;
                s_pending_save_bonds = TRUE;
            }
            tal_mutex_unlock(s_lock);
        }
        break;

    default:
        break;
    }
}

static void __ensure_stack_started(void)
{
    if (s_bt_stack_started) {
        return;
    }
    s_bt_stack_started = TRUE;
    PR_NOTICE("[bt_spk] starting Classic BT + A2DP Source");
    if (tkl_bt_classic_init("T5 AI Chat", __gap_evt_cb) != OPRT_OK) {
        PR_ERR("[bt_spk] tkl_bt_classic_init failed");
        s_bt_stack_started = FALSE;
        return;
    }
    if (tkl_bt_classic_a2dp_src_init(__a2dp_evt_cb) != OPRT_OK) {
        PR_ERR("[bt_spk] tkl_bt_classic_a2dp_src_init failed");
    }
    tal_system_sleep(200);
}

static void __worker_task(void *arg)
{
    (void)arg;

    while (s_running) {
        tal_system_sleep(200);
        uint32_t now = (uint32_t)tal_system_get_millisecond();
        BOOL_T do_save = FALSE;
        BOOL_T do_conn = FALSE;
        BOOL_T do_name = FALSE;
        BOOL_T do_inq = FALSE;
        BOOL_T need_activate = FALSE;
        uint8_t bda[6];
        uint8_t name_bda[6];

        tal_mutex_lock(s_lock);
        if ((s_scan_wanted || s_pending_connect) && !s_bt_stack_started) {
            need_activate = TRUE;
        }
        tal_mutex_unlock(s_lock);

        if (need_activate) {
            __ensure_stack_started();
        }

        tal_mutex_lock(s_lock);
        if (s_pending_save_bonds) {
            do_save = TRUE;
        }
        if (s_discovering && (now - s_inq_start_ms >= 12000)) {
            s_discovering = FALSE;
            s_inq_stop_ms = now;
        }
        if (s_pending_connect && (now - s_state_ts_ms >= 450)) {
            s_pending_connect = FALSE;
            s_discovering = FALSE;
            memcpy(bda, s_peer_bda, 6);
            do_conn = TRUE;
        }
        if (s_state == APP_BT_SPK_STATE_CONNECTING &&
            (now - s_state_ts_ms >= SPK_CONNECT_TIMEOUT_MS)) {
            PR_WARN("[bt_spk] A2DP connect timeout");
            s_state = APP_BT_SPK_STATE_FAILED;
            s_state_ts_ms = now;
        }
        if (s_scan_wanted && s_state != APP_BT_SPK_STATE_CONNECTING && !s_discovering) {
            if (now - s_last_name_req_ms >= 1400) {
                for (uint16_t i = 0; i < s_dev_count; i++) {
                    if (s_devs[i].name[0] == '\0' && !s_devs[i].name_requested) {
                        s_devs[i].name_requested = TRUE;
                        memcpy(name_bda, s_devs[i].bda, 6);
                        s_last_name_req_ms = now;
                        do_name = TRUE;
                        break;
                    }
                }
            }
            if (!do_name && (now - s_inq_stop_ms >= 2500)) {
                do_inq = TRUE;
                s_discovering = TRUE;
                s_inq_start_ms = now;
                s_inq_stop_ms = now;
            }
        }
        tal_mutex_unlock(s_lock);

        if (do_save) {
            __save_bonds_now();
        }
        if (do_name) {
            tkl_bt_classic_read_remote_name(name_bda);
        }
        if (do_conn) {
            if (tkl_bt_classic_a2dp_src_connect(bda) != OPRT_OK) {
                PR_ERR("[bt_spk] a2dp_src_connect failed");
                tal_mutex_lock(s_lock);
                s_state = APP_BT_SPK_STATE_FAILED;
                s_state_ts_ms = (uint32_t)tal_system_get_millisecond();
                tal_mutex_unlock(s_lock);
            }
        }
        if (do_inq) {
            if (tkl_bt_classic_start_discovery(SPK_INQ_LEN_UNITS) != OPRT_OK) {
                tal_mutex_lock(s_lock);
                s_discovering = FALSE;
                tal_mutex_unlock(s_lock);
            }
        }
    }
}

static int16_t __pcm_pop_sample_locked(void)
{
    if (s_pcm_count < 2) {
        return 0;
    }
    uint8_t lo = s_pcm_ring[s_pcm_tail];
    s_pcm_tail = (s_pcm_tail + 1) % SPK_PCM_RING_SIZE;
    uint8_t hi = s_pcm_ring[s_pcm_tail];
    s_pcm_tail = (s_pcm_tail + 1) % SPK_PCM_RING_SIZE;
    s_pcm_count -= 2;
    return (int16_t)(((uint16_t)hi << 8) | lo);
}

static void __audio_tx_task(void *arg)
{
    (void)arg;
    static int16_t s_frame_pcm[256];
    static uint8_t s_pkt_buf[SPK_PKT_BUF_SIZE];

    int16_t prev_sample = 0;
    int16_t curr_sample = 0;
    uint32_t phase_fp = 0;
    BOOL_T burst_active = FALSE;
    uint32_t tx_start_ms = 0;
    uint64_t samples_sent = 0;
    uint32_t last_keepalive_ms = 0;

    while (s_running) {
        tal_mutex_lock(s_lock);
        BOOL_T active = (s_state == APP_BT_SPK_STATE_CONNECTED && s_streaming && s_sbc_ready);
        tal_mutex_unlock(s_lock);

        if (!active || s_pcm_ring == NULL) {
            burst_active = FALSE;
            tal_system_sleep(30);
            continue;
        }

        uint32_t now = (uint32_t)tal_system_get_millisecond();
        tal_mutex_lock(s_pcm_lock);
        uint32_t avail = s_pcm_count;
        uint32_t last_ms = s_last_pcm_ms;
        uint32_t out_rate = s_sbc_rate;
        uint8_t out_ch = s_sbc_channels;
        uint32_t frame_samples = s_sbc_frame_samples;
        uint16_t mtu = s_a2dp_mtu;
        uint8_t vol = s_volume;
        tal_mutex_unlock(s_pcm_lock);

        if (avail < 64 && (now - last_ms > 200)) {
            burst_active = FALSE;
            if (now - last_keepalive_ms >= 1500) {
                last_keepalive_ms = now;
                memset(s_frame_pcm, 0, sizeof(s_frame_pcm));
                tal_mutex_lock(s_pcm_lock);
                int32_t enc_len = tkl_bt_classic_sbc_encode(s_frame_pcm, s_pkt_buf, SPK_PKT_BUF_SIZE);
                tal_mutex_unlock(s_pcm_lock);
                if (enc_len > 0) {
                    (void)tkl_bt_classic_a2dp_src_write_sbc(1, s_pkt_buf, (uint16_t)enc_len);
                }
            }
            tal_system_sleep(15);
            continue;
        }
        last_keepalive_ms = now;

        if (!burst_active) {
            burst_active = TRUE;
            tx_start_ms = now;
            samples_sent = 0;
        }

        uint32_t step_fp = (uint32_t)(((uint64_t)SPK_INPUT_RATE << 16) / out_rate);
        uint32_t pkt_len = 0;
        uint32_t frames_packed = 0;

        for (uint32_t f = 0; f < SPK_MAX_SBC_FRAMES_PKT; f++) {
            tal_mutex_lock(s_pcm_lock);
            for (uint32_t i = 0; i < frame_samples; i++) {
                phase_fp += step_fp;
                while (phase_fp >= 65536u) {
                    phase_fp -= 65536u;
                    prev_sample = curr_sample;
                    curr_sample = __pcm_pop_sample_locked();
                }
                int32_t frac = (int32_t)(phase_fp >> 8);
                int32_t interp = prev_sample + (((int32_t)(curr_sample - prev_sample) * frac) >> 8);
                int32_t scaled = (interp * (int32_t)vol) / 100;
                if (scaled > 32767) scaled = 32767;
                if (scaled < -32768) scaled = -32768;

                if (out_ch == 2) {
                    s_frame_pcm[i * 2]     = (int16_t)scaled;
                    s_frame_pcm[i * 2 + 1] = (int16_t)scaled;
                } else {
                    s_frame_pcm[i] = (int16_t)scaled;
                }
            }

            uint32_t rem = (mtu <= SPK_PKT_BUF_SIZE ? mtu : SPK_PKT_BUF_SIZE) - pkt_len;
            int32_t enc_len = (rem > 0) ? tkl_bt_classic_sbc_encode(s_frame_pcm, &s_pkt_buf[pkt_len], rem) : -1;
            if (enc_len > 0) {
                pkt_len += (uint32_t)enc_len;
                frames_packed++;
            }
            tal_mutex_unlock(s_pcm_lock);
        }

        if (frames_packed > 0 && pkt_len > 0) {
            if (tkl_bt_classic_a2dp_src_write_sbc((uint8_t)frames_packed, s_pkt_buf, (uint16_t)pkt_len) != OPRT_OK) {
                tal_system_sleep(40);
                tx_start_ms = (uint32_t)tal_system_get_millisecond();
                samples_sent = 0;
                continue;
            }
            samples_sent += (uint64_t)frames_packed * frame_samples;
        }

        uint32_t after_ms = (uint32_t)tal_system_get_millisecond();
        uint32_t target_ms = (uint32_t)((samples_sent * 1000ull) / out_rate);
        uint32_t elapsed_ms = after_ms - tx_start_ms;
        if (target_ms > elapsed_ms) {
            uint32_t sleep_ms = target_ms - elapsed_ms;
            if (sleep_ms > 50) {
                sleep_ms = 50;
            }
            tal_system_sleep(sleep_ms);
        } else if (elapsed_ms - target_ms > 100) {
            tx_start_ms = after_ms;
            samples_sent = 0;
        }
    }
}

/* ---- TDL audio external output callbacks ---- */

static BOOL_T __ext_audio_play(const uint8_t *data, uint32_t len)
{
    if (data == NULL || len == 0 || s_pcm_ring == NULL || s_lock == NULL) {
        return FALSE;
    }

    uint32_t offset = 0;
    while (offset < len) {
        tal_mutex_lock(s_lock);
        BOOL_T connected = (s_state == APP_BT_SPK_STATE_CONNECTED && s_streaming && s_sbc_ready);
        tal_mutex_unlock(s_lock);

        if (!connected) {
            return FALSE;
        }

        uint32_t chunk = len - offset;
        if (chunk > 2048) {
            chunk = 2048;
        }

        tal_mutex_lock(s_pcm_lock);
        if (s_pcm_count + chunk > SPK_PCM_HIGH_WATER && s_pcm_count > 0) {
            tal_mutex_unlock(s_pcm_lock);
            tal_system_sleep(10);
            continue;
        }

        uint32_t free_space = SPK_PCM_RING_SIZE - s_pcm_count;
        if (chunk > free_space) {
            uint32_t drop = (chunk - free_space + 1) & ~1u;
            if (drop > s_pcm_count) {
                drop = s_pcm_count;
            }
            s_pcm_tail = (s_pcm_tail + drop) % SPK_PCM_RING_SIZE;
            s_pcm_count -= drop;
        }

        uint32_t first = SPK_PCM_RING_SIZE - s_pcm_head;
        if (first > chunk) {
            first = chunk;
        }
        memcpy(&s_pcm_ring[s_pcm_head], data + offset, first);
        if (chunk > first) {
            memcpy(&s_pcm_ring[0], data + offset + first, chunk - first);
        }
        s_pcm_head = (s_pcm_head + chunk) % SPK_PCM_RING_SIZE;
        s_pcm_count += chunk;
        s_last_pcm_ms = (uint32_t)tal_system_get_millisecond();
        tal_mutex_unlock(s_pcm_lock);

        offset += chunk;
    }

    return TRUE;
}

static void __ext_audio_stop(void)
{
    /* Allow __audio_tx_task to drain buffered tail (~256ms) naturally on EOF. */
}

/* ---- AI UI WeChat callbacks ---- */

#if defined(ENABLE_COMP_AI_DISPLAY) && (ENABLE_COMP_AI_DISPLAY == 1)
static int __ui_bt_get_status(char *peer_name, size_t name_len, int *is_scanning)
{
    APP_BT_SPK_STATUS_T st;
    app_bt_speaker_get_status(&st);
    if (peer_name != NULL && name_len > 0) {
        snprintf(peer_name, name_len, "%s", st.peer_name);
    }
    if (is_scanning != NULL) {
        *is_scanning = st.scanning ? 1 : 0;
    }
    return (int)st.state;
}

static int __ui_bt_get_devices(uint8_t bdas[][6], char names[][33], uint8_t flags[], int max_count)
{
    APP_BT_SPK_DEV_T list[APP_BT_SPK_MAX_DEVICES];
    uint16_t cap = (max_count < APP_BT_SPK_MAX_DEVICES) ? (uint16_t)max_count : APP_BT_SPK_MAX_DEVICES;
    uint16_t n = app_bt_speaker_get_devices(list, cap);
    for (uint16_t i = 0; i < n; i++) {
        memcpy(bdas[i], list[i].bda, 6);
        snprintf(names[i], 33, "%s", list[i].name);
        flags[i] = (uint8_t)((list[i].is_connected ? 1 : 0) | (list[i].is_bonded ? 2 : 0));
    }
    return (int)n;
}

static void __ui_bt_connect(const uint8_t bda[6], const char *name)
{
    (void)app_bt_speaker_connect(bda, name);
}

static void __ui_bt_disconnect(void)
{
    (void)app_bt_speaker_disconnect();
}
#endif

OPERATE_RET app_bt_speaker_init(void)
{
    OPERATE_RET rt = OPRT_OK;

    if (s_lock == NULL) {
        TUYA_CALL_ERR_RETURN(tal_mutex_create_init(&s_lock));
    }
    if (s_pcm_lock == NULL) {
        TUYA_CALL_ERR_RETURN(tal_mutex_create_init(&s_pcm_lock));
    }
    if (s_pcm_ring == NULL) {
#if defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM == 1)
        s_pcm_ring = (uint8_t *)tal_psram_malloc(SPK_PCM_RING_SIZE);
#else
        s_pcm_ring = (uint8_t *)tal_malloc(SPK_PCM_RING_SIZE);
#endif
        if (s_pcm_ring == NULL) {
            PR_ERR("[bt_spk] PCM ring alloc failed");
            return OPRT_MALLOC_FAILED;
        }
    }

    __load_bonds();
    s_running = TRUE;

    if (s_worker == NULL) {
        THREAD_CFG_T cfg = {
            .stackDepth = 4096,
            .priority   = THREAD_PRIO_3,
            .thrdname   = "bt_spk_mgr",
#if defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM == 1)
            .psram_mode = 1,
#endif
        };
        TUYA_CALL_ERR_RETURN(tal_thread_create_and_start(&s_worker, NULL, NULL, __worker_task, NULL, &cfg));
    }
    if (s_audio_thrd == NULL) {
        THREAD_CFG_T cfg = {
            .stackDepth = 4096,
            .priority   = THREAD_PRIO_2,
            .thrdname   = "bt_a2dp_tx",
#if defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM == 1)
            .psram_mode = 1,
#endif
        };
        TUYA_CALL_ERR_RETURN(tal_thread_create_and_start(&s_audio_thrd, NULL, NULL, __audio_tx_task, NULL, &cfg));
    }

    const TDL_AUDIO_EXT_OUTPUT_T ext_out = {
        .play       = __ext_audio_play,
        .stop       = __ext_audio_stop,
        .volume_set = app_bt_speaker_set_volume,
    };
    tdl_audio_register_ext_output(&ext_out);

#if defined(ENABLE_COMP_AI_DISPLAY) && (ENABLE_COMP_AI_DISPLAY == 1)
    const AI_UI_BT_SPEAKER_INTFS_T ui_intfs = {
        .scan_start  = app_bt_speaker_scan_start,
        .scan_stop   = app_bt_speaker_scan_stop,
        .get_status  = __ui_bt_get_status,
        .get_devices = __ui_bt_get_devices,
        .connect     = __ui_bt_connect,
        .disconnect  = __ui_bt_disconnect,
    };
    ai_ui_bt_speaker_register(&ui_intfs);
#endif

    PR_NOTICE("[bt_spk] A2DP Source speaker module initialized");
    return OPRT_OK;
}

OPERATE_RET app_bt_speaker_deinit(void)
{
    tdl_audio_register_ext_output(NULL);
#if defined(ENABLE_COMP_AI_DISPLAY) && (ENABLE_COMP_AI_DISPLAY == 1)
    ai_ui_bt_speaker_register(NULL);
#endif
    (void)app_bt_speaker_disconnect();
    app_bt_speaker_scan_stop();
    s_running = FALSE;

    if (s_bt_stack_started) {
        tkl_bt_classic_a2dp_src_deinit();
        tkl_bt_classic_deinit();
        s_bt_stack_started = FALSE;
    }
    return OPRT_OK;
}

void app_bt_speaker_scan_start(void)
{
    tal_mutex_lock(s_lock);
    s_scan_wanted = TRUE;
    s_inq_stop_ms = 0;
    for (uint16_t i = 0; i < s_dev_count; i++) {
        if (s_devs[i].name[0] == '\0') {
            s_devs[i].name_requested = FALSE;
        }
    }
    tal_mutex_unlock(s_lock);
}

void app_bt_speaker_scan_stop(void)
{
    BOOL_T cancel = FALSE;
    tal_mutex_lock(s_lock);
    s_scan_wanted = FALSE;
    cancel = s_discovering;
    tal_mutex_unlock(s_lock);

    if (cancel) {
        tkl_bt_classic_cancel_discovery();
    }
}

OPERATE_RET app_bt_speaker_connect(const uint8_t bda[6], const char *name)
{
    if (bda == NULL) {
        return OPRT_INVALID_PARM;
    }

    BOOL_T cancel_inq = FALSE;
    BOOL_T disconn_old = FALSE;
    uint8_t old_bda[6];

    tal_mutex_lock(s_lock);
    if (s_state == APP_BT_SPK_STATE_CONNECTED && memcmp(s_peer_bda, bda, 6) == 0) {
        tal_mutex_unlock(s_lock);
        return OPRT_OK;
    }
    if (s_state == APP_BT_SPK_STATE_CONNECTED) {
        disconn_old = TRUE;
        memcpy(old_bda, s_peer_bda, 6);
    }
    memcpy(s_peer_bda, bda, 6);
    if (name != NULL && name[0] != '\0') {
        snprintf(s_peer_name, sizeof(s_peer_name), "%s", name);
    } else {
        __fmt_addr(bda, s_peer_name, sizeof(s_peer_name));
    }
    s_state = APP_BT_SPK_STATE_CONNECTING;
    s_streaming = FALSE;
    s_state_ts_ms = (uint32_t)tal_system_get_millisecond();
    s_pending_connect = TRUE;
    s_scan_wanted = FALSE;
    cancel_inq = s_discovering;
    tal_mutex_unlock(s_lock);

    if (disconn_old) {
        tkl_bt_classic_a2dp_src_disconnect(old_bda);
    }
    if (cancel_inq) {
        tkl_bt_classic_cancel_discovery();
    }
    return OPRT_OK;
}

OPERATE_RET app_bt_speaker_disconnect(void)
{
    uint8_t bda[6];
    BOOL_T was_active = FALSE;

    tal_mutex_lock(s_lock);
    was_active = (s_state == APP_BT_SPK_STATE_CONNECTED || s_state == APP_BT_SPK_STATE_CONNECTING);
    memcpy(bda, s_peer_bda, 6);
    s_state = APP_BT_SPK_STATE_IDLE;
    s_streaming = FALSE;
    s_pending_connect = FALSE;
    tal_mutex_unlock(s_lock);

    __pcm_flush();
    if (was_active) {
        tkl_bt_classic_a2dp_src_disconnect(bda);
    }
    return OPRT_OK;
}

uint16_t app_bt_speaker_get_devices(APP_BT_SPK_DEV_T *out, uint16_t max_count)
{
    if (out == NULL || max_count == 0) {
        return 0;
    }
    uint16_t n = 0;
    tal_mutex_lock(s_lock);

    for (uint8_t i = 0; i < s_bonds.count && n < max_count; i++) {
        memcpy(out[n].bda, s_bonds.entries[i].bda, 6);
        if (s_bonds.entries[i].name[0] != '\0') {
            snprintf(out[n].name, sizeof(out[n].name), "%s", s_bonds.entries[i].name);
        } else {
            __fmt_addr(s_bonds.entries[i].bda, out[n].name, sizeof(out[n].name));
        }
        out[n].is_bonded = TRUE;
        out[n].is_connected = (s_state == APP_BT_SPK_STATE_CONNECTED &&
                               memcmp(s_peer_bda, out[n].bda, 6) == 0) ? TRUE : FALSE;
        n++;
    }

    for (uint16_t i = 0; i < s_dev_count && n < max_count; i++) {
        BOOL_T dup = FALSE;
        for (uint16_t j = 0; j < n; j++) {
            if (memcmp(out[j].bda, s_devs[i].bda, 6) == 0) {
                if (s_devs[i].name[0] != '\0') {
                    snprintf(out[j].name, sizeof(out[j].name), "%s", s_devs[i].name);
                }
                dup = TRUE;
                break;
            }
        }
        if (dup) {
            continue;
        }
        memcpy(out[n].bda, s_devs[i].bda, 6);
        if (s_devs[i].name[0] != '\0') {
            snprintf(out[n].name, sizeof(out[n].name), "%s", s_devs[i].name);
        } else {
            __fmt_addr(s_devs[i].bda, out[n].name, sizeof(out[n].name));
        }
        out[n].is_bonded = FALSE;
        out[n].is_connected = (s_state == APP_BT_SPK_STATE_CONNECTED &&
                               memcmp(s_peer_bda, out[n].bda, 6) == 0) ? TRUE : FALSE;
        n++;
    }

    tal_mutex_unlock(s_lock);
    return n;
}

void app_bt_speaker_get_status(APP_BT_SPK_STATUS_T *out)
{
    if (out == NULL) {
        return;
    }
    tal_mutex_lock(s_lock);
    out->state = s_state;
    out->streaming = s_streaming;
    out->scanning = s_scan_wanted || s_discovering;
    memcpy(out->peer_bda, s_peer_bda, 6);
    snprintf(out->peer_name, sizeof(out->peer_name), "%s", s_peer_name);
    out->sample_rate = s_sbc_rate;
    out->channels = s_sbc_channels;
    tal_mutex_unlock(s_lock);
}

void app_bt_speaker_set_volume(uint8_t vol_0_100)
{
    if (vol_0_100 > 100) {
        vol_0_100 = 100;
    }
    s_volume = vol_0_100;
}
