/**
 * @file tcp_upload_bench.c
 * @brief Standalone TCP upload benchmark for the H779 + VW553 path.
 *
 * The host selects one of two modes after connecting:
 *   1. upload-only: device uploads synthetic audio and nothing is sent down.
 *   2. full-duplex: the host streams audio down while the device uploads.
 *
 * The benchmark deliberately bypasses cloud, TLS, AI and display so a slow
 * result points at the AT socket, SPI transport or VW553 lwIP path.
 */

#include "at_device.h"
#include "at_spi_transport.h"
#include "tal_api.h"
#include "tal_network.h"
#include "tal_network_register.h"
#include "tal_wifi.h"
#include "tkl_output.h"

#include <stdio.h>
#include <string.h>

#ifndef TCP_BENCH_WIFI_SSID
#define TCP_BENCH_WIFI_SSID ""
#endif
#ifndef TCP_BENCH_WIFI_PASSWORD
#define TCP_BENCH_WIFI_PASSWORD ""
#endif

#define TCP_BENCH_PORT          9000U
#define TCP_BENCH_TOTAL_BYTES   (1024U * 1024U)
#define TCP_BENCH_MAX_DOWN_BYTES (4U * 1024U * 1024U)
#define TCP_BENCH_MAX_CHUNK     4096U
#define TCP_BENCH_CONTROL_LEN   29U
#define TCP_BENCH_REQUEST_MAGIC 0x51524542U
#define TCP_BENCH_HEADER_MAGIC  0x42454E43U
#define TCP_BENCH_REQUEST_WORDS 5U
#define TCP_BENCH_HEADER_WORDS  5U
#define TCP_BENCH_RX_WAIT_MS    360000U
#define TCP_BENCH_RX_POLL_MS    200U
#define TCP_BENCH_BACKPRESSURE_WAIT_MS 5U
#define TCP_BENCH_FWDGT_CTL     (*(volatile uint32_t *)0x58004800U)
#define TCP_BENCH_FWDGT_RELOAD  0xAAAAU

#define TCP_BENCH_MODE_UPLOAD_ONLY 1U
#define TCP_BENCH_MODE_FULL_DUPLEX 2U

static THREAD_HANDLE s_tcp_bench_thread;
static THREAD_HANDLE s_tcp_bench_rx_thread;
static uint8_t s_tcp_bench_payload[TCP_BENCH_MAX_CHUNK];
static uint8_t s_tcp_bench_rx_payload[TCP_BENCH_MAX_CHUNK];

typedef struct {
    int fd;
    uint32_t expected;
    uint32_t started_ms;
    uint32_t last_data_ms;
    uint32_t max_gap_ms;
    volatile uint32_t received;
    volatile uint32_t checksum;
    volatile int32_t error;
    volatile bool done;
} tcp_bench_rx_ctx_t;

typedef struct {
    uint32_t calls;
    uint32_t total_ms;
    uint32_t max_ms;
    uint32_t over_20ms;
    uint32_t over_50ms;
    uint32_t over_100ms;
} tcp_bench_tx_stats_t;

volatile uint32_t g_tcp_bench_stage;
char g_tcp_bench_ip[16];
at_spi_transport_diag_t g_tcp_bench_spi_diag;
volatile int32_t g_tcp_bench_stage_ret;
volatile uint32_t g_tcp_bench_runs;
volatile uint32_t g_tcp_bench_last_mode;
volatile uint32_t g_tcp_bench_last_sent;
volatile uint32_t g_tcp_bench_last_elapsed_ms;
volatile uint32_t g_tcp_bench_last_rate;
volatile uint32_t g_tcp_bench_last_calls;
volatile uint32_t g_tcp_bench_last_max_call_ms;
volatile uint32_t g_tcp_bench_last_backpressure;
volatile uint32_t g_tcp_bench_last_over_50ms;
volatile uint32_t g_tcp_bench_last_over_100ms;
volatile int32_t g_tcp_bench_last_error;
volatile bool g_tcp_bench_last_control_ok;
volatile uint32_t g_tcp_bench_last_rx_bytes;
volatile uint32_t g_tcp_bench_last_rx_checksum;
volatile uint32_t g_tcp_bench_last_rx_max_gap_ms;
volatile int32_t g_tcp_bench_last_rx_error;
volatile bool g_tcp_bench_last_rx_ok;

static void tcp_bench_wifi_event(WF_EVENT_E event, void *arg)
{
    (void)arg;
    PR_INFO("tcp_upload_bench wifi event=%d", event);
}

static int tcp_bench_send_all(int fd, const uint8_t *data, uint32_t length)
{
    uint32_t sent = 0U;
    while (sent < length) {
        int result = tal_net_send(fd, data + sent, length - sent);
        if (result == UNW_EAGAIN || result == UNW_EWOULDBLOCK) {
            /* Queue-full is a transient, fast-feedback condition. The real
             * audio writer already retries EAGAIN; mirror that behavior so the
             * benchmark measures queue latency instead of treating healthy
             * short-term backpressure as a dead connection. */
            ++g_tcp_bench_last_backpressure;
            tal_system_sleep(TCP_BENCH_BACKPRESSURE_WAIT_MS);
            continue;
        }
        if (result <= 0) {
            return result;
        }
        sent += (uint32_t)result;
    }
    return (int)sent;
}

static int tcp_bench_recv_exact(int fd, uint8_t *data, uint32_t length)
{
    uint32_t received = 0U;
    while (received < length) {
        int result = tal_net_recv(fd, data + received, length - received);
        if (result <= 0) {
            return result;
        }
        received += (uint32_t)result;
    }
    return (int)received;
}

static uint32_t tcp_bench_checksum_update(uint32_t checksum, const uint8_t *data, uint32_t length)
{
    for (uint32_t i = 0U; i < length; ++i) {
        checksum = checksum * 33U + data[i];
    }
    return checksum;
}

static void tcp_bench_rx_task(void *arg)
{
    tcp_bench_rx_ctx_t *ctx = arg;
    while (ctx->received < ctx->expected) {
        TUYA_FD_SET_T readfds;
        (void)tal_net_fd_zero(&readfds);
        (void)tal_net_fd_set(ctx->fd, &readfds);
        int ready = tal_net_select(ctx->fd + 1, &readfds, NULL, NULL, TCP_BENCH_RX_POLL_MS);
        if (ready == 0) {
            continue;
        }
        if (ready < 0 || !tal_net_fd_isset(ctx->fd, &readfds)) {
            ctx->error = ready < 0 ? ready : -1;
            tal_system_sleep(5U);
            continue;
        }
        uint32_t remaining = ctx->expected - ctx->received;
        uint32_t request = remaining < sizeof(s_tcp_bench_rx_payload)
                               ? remaining
                               : sizeof(s_tcp_bench_rx_payload);
        int result = tal_net_recv(ctx->fd, s_tcp_bench_rx_payload, request);
        if (result > 0) {
            uint32_t now = tal_system_get_millisecond();
            uint32_t previous = ctx->last_data_ms ? ctx->last_data_ms : ctx->started_ms;
            uint32_t gap = now - previous;
            if (gap > ctx->max_gap_ms) {
                ctx->max_gap_ms = gap;
            }
            ctx->last_data_ms = now;
            ctx->error = 0;
            ctx->checksum = tcp_bench_checksum_update(ctx->checksum, s_tcp_bench_rx_payload,
                                                       (uint32_t)result);
            ctx->received += (uint32_t)result;
            TCP_BENCH_FWDGT_CTL = TCP_BENCH_FWDGT_RELOAD;
            continue;
        }
        if (result == 0) {
            break;
        }
        ctx->error = result;
        tal_system_sleep(5U);
    }
    ctx->done = true;
    tal_thread_delete(s_tcp_bench_rx_thread);
    s_tcp_bench_rx_thread = NULL;
}

static bool tcp_bench_start_rx(int fd, uint32_t expected, tcp_bench_rx_ctx_t *ctx)
{
    *ctx = (tcp_bench_rx_ctx_t){
        .fd = fd,
        .expected = expected,
        .started_ms = tal_system_get_millisecond(),
    };
    (void)tal_net_set_timeout(fd, 1000, TRANS_RECV);
    THREAD_CFG_T cfg = {0};
    cfg.stackDepth = 4096U;
    cfg.priority = THREAD_PRIO_2;
    cfg.thrdname = "tcp_bench_rx";
    return tal_thread_create_and_start(&s_tcp_bench_rx_thread, NULL, NULL,
                                       tcp_bench_rx_task, ctx, &cfg) == OPRT_OK;
}

static void tcp_bench_tx_stats_add(tcp_bench_tx_stats_t *stats, uint32_t elapsed_ms)
{
    stats->calls++;
    stats->total_ms += elapsed_ms;
    if (elapsed_ms > stats->max_ms) {
        stats->max_ms = elapsed_ms;
    }
    if (elapsed_ms > 20U) {
        stats->over_20ms++;
    }
    if (elapsed_ms > 50U) {
        stats->over_50ms++;
    }
    if (elapsed_ms > 100U) {
        stats->over_100ms++;
    }
}

static void tcp_bench_serve_connection(int fd, const char *peer)
{
    g_tcp_bench_last_backpressure = 0U;
    uint32_t request[TCP_BENCH_REQUEST_WORDS] = {0};
    (void)tal_net_set_timeout(fd, 5000, TRANS_RECV);
    /* The real TLS audio path has an explicit send timeout and therefore uses
     * synchronous stream writes. Keep the benchmark on the same semantics so
     * it cannot report frame bytes as sent while an async worker later drops
     * them under SEND BUSY. */
    (void)tal_net_set_timeout(fd, 5000, TRANS_SEND);
    int request_result = tcp_bench_recv_exact(fd, (uint8_t *)request, sizeof(request));
    if (request_result != (int)sizeof(request) ||
        request[0] != TCP_BENCH_REQUEST_MAGIC ||
        (request[1] != TCP_BENCH_MODE_UPLOAD_ONLY &&
         request[1] != TCP_BENCH_MODE_FULL_DUPLEX) ||
        request[2] > TCP_BENCH_MAX_DOWN_BYTES ||
        request[3] == 0U || request[3] > TCP_BENCH_MAX_CHUNK ||
        request[4] > 1000U) {
        PR_ERR("BENCH invalid request ret=%d mode=%u down=%u chunk=%u gap=%u",
               request_result, request[1], request[2], request[3], request[4]);
        return;
    }

    uint32_t mode = request[1];
    uint32_t download_bytes = mode == TCP_BENCH_MODE_FULL_DUPLEX ? request[2] : 0U;
    uint32_t upload_chunk = request[3];
    uint32_t upload_gap_ms = request[4];
    uint32_t header[TCP_BENCH_HEADER_WORDS] = {
        TCP_BENCH_HEADER_MAGIC,
        TCP_BENCH_TOTAL_BYTES,
        download_bytes,
        TCP_BENCH_CONTROL_LEN,
        mode,
    };
    int result = tcp_bench_send_all(fd, (const uint8_t *)header, sizeof(header));
    if (result <= 0) {
        PR_ERR("BENCH header send failed ret=%d", result);
        return;
    }

    tcp_bench_rx_ctx_t rx_ctx = {0};
    bool rx_started = false;
    if (download_bytes != 0U) {
        rx_started = tcp_bench_start_rx(fd, download_bytes, &rx_ctx);
        if (!rx_started) {
            PR_ERR("BENCH RX thread start failed");
            return;
        }
    }

    tcp_bench_tx_stats_t tx_stats = {0};
    uint32_t sent_bytes = 0U;
    int32_t last_error = 0;
    SYS_TIME_T start_ms = tal_system_get_millisecond();
    SYS_TIME_T next_frame_ms = start_ms;
    while (sent_bytes < TCP_BENCH_TOTAL_BYTES) {
        uint32_t remaining = TCP_BENCH_TOTAL_BYTES - sent_bytes;
        uint32_t current = remaining < upload_chunk ? remaining : upload_chunk;
        SYS_TIME_T call_start = tal_system_get_millisecond();
        int sent = tcp_bench_send_all(fd, s_tcp_bench_payload, current);
        uint32_t call_elapsed = (uint32_t)(tal_system_get_millisecond() - call_start);
        tcp_bench_tx_stats_add(&tx_stats, call_elapsed);
        if (sent <= 0) {
            last_error = sent;
            break;
        }
        TCP_BENCH_FWDGT_CTL = TCP_BENCH_FWDGT_RELOAD;
        sent_bytes += (uint32_t)sent;
        if (sent_bytes < TCP_BENCH_TOTAL_BYTES && upload_gap_ms != 0U) {
            /* Model a capture clock, not "send time + gap". A 32 KiB/s audio
             * stream produces one 2560-byte frame every 80 ms; the next send
             * is due one interval after the previous frame started. */
            next_frame_ms += upload_gap_ms;
            SYS_TIME_T now_ms = tal_system_get_millisecond();
            if ((int32_t)(next_frame_ms - now_ms) > 0) {
                tal_system_sleep((uint32_t)(next_frame_ms - now_ms));
            } else {
                next_frame_ms = now_ms;
            }
        }
    }

    bool control_ok = false;
    uint32_t control_ms = 0U;
    if (last_error == 0) {
        SYS_TIME_T control_start_ms = tal_system_get_millisecond();
        result = tcp_bench_send_all(fd, s_tcp_bench_payload, TCP_BENCH_CONTROL_LEN);
        control_ms = (uint32_t)(tal_system_get_millisecond() - control_start_ms);
        control_ok = result > 0;
        if (!control_ok) {
            last_error = result;
        }
    }

    uint32_t rx_wait_ms = 0U;
    while (rx_started && !rx_ctx.done && rx_wait_ms < TCP_BENCH_RX_WAIT_MS) {
        tal_system_sleep(20U);
        rx_wait_ms += 20U;
        TCP_BENCH_FWDGT_CTL = TCP_BENCH_FWDGT_RELOAD;
    }
    if (rx_started && !rx_ctx.done) {
        rx_ctx.error = -3;
    }
    bool rx_ok = !rx_started ||
                 (rx_ctx.received == download_bytes && rx_ctx.error == 0);

    uint32_t elapsed_ms = (uint32_t)(tal_system_get_millisecond() - start_ms);
    uint32_t elapsed_nonzero_ms = elapsed_ms == 0U ? 1U : elapsed_ms;
    uint32_t bytes_per_second = (uint32_t)(((uint64_t)sent_bytes * 1000U) / elapsed_nonzero_ms);
    uint32_t avg_call_ms = tx_stats.calls ? tx_stats.total_ms / tx_stats.calls : 0U;
    PR_NOTICE("BENCH mode=%s peer=%s tx=%u calls=%u backpressure=%u chunk=%u gap=%ums elapsed=%ums "
              "tx_rate=%uB/s call_avg=%ums call_max=%ums over20=%u over50=%u over100=%u "
              "control=%s/%ums rx=%u/%u rx_ok=%d rx_sum=%08x rx_max_gap=%ums rx_err=%d tx_err=%d",
              mode == TCP_BENCH_MODE_FULL_DUPLEX ? "full-duplex" : "upload-only",
              peer, sent_bytes, tx_stats.calls, g_tcp_bench_last_backpressure, upload_chunk,
              upload_gap_ms, elapsed_ms,
              bytes_per_second, avg_call_ms, tx_stats.max_ms, tx_stats.over_20ms,
              tx_stats.over_50ms, tx_stats.over_100ms, control_ok ? "ok" : "fail", control_ms,
              rx_ctx.received, download_bytes, rx_ok, rx_ctx.checksum, rx_ctx.max_gap_ms,
              rx_ctx.error, last_error);

    g_tcp_bench_last_mode = mode;
    g_tcp_bench_last_sent = sent_bytes;
    g_tcp_bench_last_elapsed_ms = elapsed_ms;
    g_tcp_bench_last_rate = bytes_per_second;
    g_tcp_bench_last_calls = tx_stats.calls;
    g_tcp_bench_last_max_call_ms = tx_stats.max_ms;
    g_tcp_bench_last_over_50ms = tx_stats.over_50ms;
    g_tcp_bench_last_over_100ms = tx_stats.over_100ms;
    g_tcp_bench_last_error = last_error;
    g_tcp_bench_last_control_ok = control_ok;
    g_tcp_bench_last_rx_bytes = rx_ctx.received;
    g_tcp_bench_last_rx_checksum = rx_ctx.checksum;
    g_tcp_bench_last_rx_max_gap_ms = rx_ctx.max_gap_ms;
    g_tcp_bench_last_rx_error = rx_ctx.error;
    g_tcp_bench_last_rx_ok = rx_ok;
    g_tcp_bench_runs++;
}

static void tcp_bench_task(void *arg)
{
    (void)arg;
    OPERATE_RET result;
    NW_IP_S ip = {0};

    g_tcp_bench_stage = 1U;
    tkl_log_output("BENCH task start\r\n");

    if (TCP_BENCH_WIFI_SSID[0] == '\0' || TCP_BENCH_WIFI_PASSWORD[0] == '\0') {
        PR_ERR("TCP_BENCH_WIFI_SSID/PASSWORD were not provided at build time");
        goto exit;
    }

    g_tcp_bench_stage = 2U;
    tkl_log_output("BENCH network_card_init begin\r\n");
    result = tal_network_card_init();
    g_tcp_bench_stage_ret = result;
    g_tcp_bench_stage = 3U;
    tkl_log_output("BENCH network_card_init rt=%d\r\n", result);
    if (result != OPRT_OK) {
        PR_ERR("tal_network_card_init failed: %d", result);
        goto exit;
    }
    g_tcp_bench_stage = 4U;
    /* VW553 prints VW553_AT_READY before WiFi/PHY/BLE initialization has
     * completed. Give its SPI slave task time to arm DMA before the first
     * HELLO/AT probe; otherwise the first frames are discarded and the AT
     * session can stay in START phase. */
    tal_system_sleep(3000U);
    tkl_log_output("BENCH wifi_init begin\r\n");
    for (uint32_t attempt = 1U; attempt <= 3U; ++attempt) {
        result = tal_wifi_init(tcp_bench_wifi_event);
        if (result == OPRT_OK) {
            break;
        }
        PR_WARN("wifi_init failed attempt=%u/3 ret=%d; waiting for VW553 SPI ready",
                attempt, result);
        tkl_log_output("BENCH wifi_init retry=%u/3 ret=%d\r\n", attempt, result);
        tal_system_sleep(1500U);
    }
    at_spi_transport_diag_get(&g_tcp_bench_spi_diag);
    g_tcp_bench_stage_ret = result;
    g_tcp_bench_stage = 5U;
    tkl_log_output("BENCH wifi_init rt=%d\r\n", result);
    if (result != OPRT_OK) {
        PR_ERR("tal_wifi_init failed: %d", result);
        goto exit;
    }
    (void)tal_wifi_set_work_mode(WWM_STATION);
    g_tcp_bench_stage = 6U;
    tkl_log_output("BENCH wifi_connect begin\r\n");
    result = tal_wifi_station_connect((int8_t *)TCP_BENCH_WIFI_SSID,
                                      (int8_t *)TCP_BENCH_WIFI_PASSWORD);
    g_tcp_bench_stage_ret = result;
    g_tcp_bench_stage = 7U;
    tkl_log_output("BENCH wifi_connect rt=%d\r\n", result);
    if (result != OPRT_OK) {
        PR_ERR("wifi connect failed: %d", result);
        goto exit;
    }
    g_tcp_bench_stage = 8U;
    result = tal_wifi_get_ip(WF_STATION, &ip);
    snprintf(g_tcp_bench_ip, sizeof(g_tcp_bench_ip), "%s", ip.ip);
    g_tcp_bench_stage_ret = result;
    g_tcp_bench_stage = 9U;
    PR_NOTICE("tcp_upload_bench ready ip=%s port=%u ret=%d", ip.ip, TCP_BENCH_PORT, result);

    int listen_fd = tal_net_socket_create(PROTOCOL_TCP);
    if (listen_fd < 0) {
        PR_ERR("socket create failed: %d", listen_fd);
        goto exit;
    }
    (void)tal_net_set_reuse(listen_fd);
    result = tal_net_bind(listen_fd, TY_IPADDR_ANY, TCP_BENCH_PORT);
    if (result == 0) {
        result = tal_net_listen(listen_fd, 1);
    }
    if (result < 0) {
        PR_ERR("listen failed: %d", result);
        tal_net_close(listen_fd);
        goto exit;
    }
    g_tcp_bench_stage = 10U;
    PR_NOTICE("tcp_upload_bench listening on %u", TCP_BENCH_PORT);

    for (uint32_t i = 0U; i < sizeof(s_tcp_bench_payload); ++i) {
        s_tcp_bench_payload[i] = (uint8_t)(i * 31U + 7U);
    }

    for (;;) {
        TUYA_IP_ADDR_T peer_address = 0;
        uint16_t peer_port = 0;
        int fd = tal_net_accept(listen_fd, &peer_address, &peer_port);
        if (fd < 0) {
            PR_ERR("accept failed: %d", fd);
            break;
        }
        PR_NOTICE("tcp_upload_bench accepted %s:%u", tal_net_addr2str(peer_address), peer_port);
        tcp_bench_serve_connection(fd, tal_net_addr2str(peer_address));
        tal_net_close(fd);
    }
    tal_net_close(listen_fd);

exit:
    tal_thread_delete(s_tcp_bench_thread);
    s_tcp_bench_thread = NULL;
}

void tuya_app_main(void)
{
    g_tcp_bench_stage = 100U;
    tkl_log_output("BENCH tuya_app_main enter\r\n");
    tal_log_init(TAL_LOG_LEVEL_DEBUG, 4096, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    tal_sw_timer_init();
    g_tcp_bench_stage = 101U;

    THREAD_CFG_T cfg = {0};
    cfg.stackDepth = 4096U;
    cfg.priority = THREAD_PRIO_2;
    cfg.thrdname = "tcp_upload_bench";
    OPERATE_RET result = tal_thread_create_and_start(&s_tcp_bench_thread, NULL, NULL,
                                                     tcp_bench_task, NULL, &cfg);
    g_tcp_bench_stage_ret = result;
    g_tcp_bench_stage = 102U;
    tkl_log_output("BENCH thread create rt=%d\r\n", result);
    if (result != OPRT_OK) {
        PR_ERR("create tcp_upload_bench thread failed: %d", result);
    }
}
