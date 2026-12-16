/**
 * @file tcp_client_bench.c
 * @brief Board-as-client TCP benchmark against a Windows TCP server.
 */

#include "at_spi_transport.h"
#include "tal_api.h"
#include "tal_network.h"
#include "tal_network_register.h"
#include "tal_wifi.h"
#include "tkl_output.h"

#include <stdio.h>
#include <string.h>

#ifndef TCP_CLIENT_BENCH_SERVER_IP
#define TCP_CLIENT_BENCH_SERVER_IP ""
#endif
#ifndef TCP_CLIENT_BENCH_WIFI_SSID
#define TCP_CLIENT_BENCH_WIFI_SSID ""
#endif
#ifndef TCP_CLIENT_BENCH_WIFI_PASSWORD
#define TCP_CLIENT_BENCH_WIFI_PASSWORD ""
#endif

#define BENCH_PORT              9000U
#define BENCH_UPLOAD_BYTES      (1024U * 1024U)
#define BENCH_DOWNLOAD_BYTES    (256U * 1024U)
#define BENCH_MAX_CHUNK         4096U
#define BENCH_CONTROL_LEN       29U
#define BENCH_MAGIC             0x434C424EU
#define BENCH_ACK_MAGIC         0x4B434142U
#define BENCH_MODE_UPLOAD       1U
#define BENCH_MODE_FULL         2U
#define BENCH_RX_POLL_MS        200U
#define BENCH_BACKPRESSURE_MS   5U
#define BENCH_FRAME_TIMEOUT_MS  22000U
#define BENCH_RECV_TIMEOUT_MS   5000U
#define BENCH_CONNECT_RETRY_MS  10000U
#define BENCH_FWDGT_CTL         (*(volatile uint32_t *)0x58004800U)
#define BENCH_FWDGT_RELOAD      0xAAAAU

typedef struct {
    uint32_t calls;
    uint32_t total_ms;
    uint32_t max_ms;
    uint32_t over_50ms;
    uint32_t over_100ms;
    uint32_t backpressure;
} tx_stats_t;

typedef struct {
    int fd;
    uint32_t expected;
    uint32_t started_ms;
    uint32_t last_data_ms;
    uint32_t max_gap_ms;
    volatile uint32_t received;
    volatile uint32_t mismatches;
    volatile uint32_t checksum;
    volatile int32_t error;
    volatile bool done;
    volatile bool cancel;
} rx_ctx_t;

static THREAD_HANDLE s_rx_thread;
static uint8_t s_tx_payload[BENCH_MAX_CHUNK];
static uint8_t s_rx_payload[BENCH_MAX_CHUNK];
volatile uint32_t g_tcp_client_bench_stage;
volatile int32_t g_tcp_client_bench_stage_ret;
volatile uint32_t g_tcp_client_bench_connect_attempts;

static uint32_t bench_now_ms(void)
{
    return tal_system_get_millisecond();
}

static uint32_t checksum_update(uint32_t checksum, const uint8_t *data, uint32_t length)
{
    for (uint32_t i = 0U; i < length; ++i) {
        checksum = checksum * 33U + data[i];
    }
    return checksum;
}

static void wifi_event(WF_EVENT_E event, void *arg)
{
    (void)arg;
    PR_INFO("tcp_client_bench wifi event=%d", event);
}

static int recv_exact(int fd, void *data, uint32_t length)
{
    uint8_t *cursor = data;
    uint32_t received = 0U;
    while (received < length) {
        int result = tal_net_recv(fd, cursor + received, length - received);
        if (result <= 0) {
            return result;
        }
        received += (uint32_t)result;
    }
    return (int)received;
}

static int send_frame(int fd, const uint8_t *data, uint32_t length, tx_stats_t *stats)
{
    uint32_t sent = 0U;
    uint32_t start = bench_now_ms();
    while (sent < length) {
        uint32_t elapsed = bench_now_ms() - start;
        if (elapsed >= BENCH_FRAME_TIMEOUT_MS) {
            PR_ERR("CLIENT_BENCH send timeout sent=%u/%u elapsed=%ums", sent, length, elapsed);
            return UNW_EAGAIN;
        }
        if (tal_net_set_timeout(fd, BENCH_FRAME_TIMEOUT_MS - elapsed, TRANS_SEND) != OPRT_OK) {
            PR_ERR("CLIENT_BENCH cannot set send timeout");
            return -1;
        }
        int result = tal_net_send(fd, data + sent, length - sent);
        if (result > 0) sent += (uint32_t)result;
        elapsed = bench_now_ms() - start;
        if (elapsed >= BENCH_FRAME_TIMEOUT_MS) {
            PR_ERR("CLIENT_BENCH send timeout sent=%u/%u elapsed=%ums ret=%d", sent, length, elapsed, result);
            return UNW_EAGAIN;
        }
        if (result == UNW_EAGAIN || result == UNW_EWOULDBLOCK) {
            if (stats) ++stats->backpressure;
            uint32_t left = BENCH_FRAME_TIMEOUT_MS - elapsed;
            tal_system_sleep(left < BENCH_BACKPRESSURE_MS ? left : BENCH_BACKPRESSURE_MS);
            continue;
        }
        if (result <= 0) {
            return result;
        }
    }
    if (stats) {
        uint32_t elapsed = bench_now_ms() - start;
        ++stats->calls;
        stats->total_ms += elapsed;
        if (elapsed > stats->max_ms) stats->max_ms = elapsed;
        if (elapsed > 50U) ++stats->over_50ms;
        if (elapsed > 100U) ++stats->over_100ms;
    }
    return (int)sent;
}

static void rx_task(void *arg)
{
    rx_ctx_t *ctx = arg;
    while (!ctx->cancel && ctx->received < ctx->expected) {
        uint32_t last = ctx->last_data_ms ? ctx->last_data_ms : ctx->started_ms;
        if (bench_now_ms() - last >= BENCH_RECV_TIMEOUT_MS) {
            PR_ERR("CLIENT_BENCH rx idle timeout received=%u/%u", ctx->received, ctx->expected);
            ctx->error = UNW_EAGAIN;
            break;
        }
        TUYA_FD_SET_T readfds;
        (void)tal_net_fd_zero(&readfds);
        (void)tal_net_fd_set(ctx->fd, &readfds);
        int ready = tal_net_select(ctx->fd + 1, &readfds, NULL, NULL, BENCH_RX_POLL_MS);
        if (ready == 0) continue;
        if (ready < 0 || !tal_net_fd_isset(ctx->fd, &readfds)) {
            ctx->error = ready < 0 ? ready : -1;
            tal_system_sleep(5U);
            continue;
        }
        uint32_t remaining = ctx->expected - ctx->received;
        uint32_t request = remaining < sizeof(s_rx_payload) ? remaining : sizeof(s_rx_payload);
        int result = tal_net_recv(ctx->fd, s_rx_payload, request);
        if (result > 0) {
            uint32_t now = bench_now_ms();
            uint32_t previous = ctx->last_data_ms ? ctx->last_data_ms : ctx->started_ms;
            uint32_t gap = now - previous;
            if (gap > ctx->max_gap_ms) ctx->max_gap_ms = gap;
            ctx->last_data_ms = now;
            for (int i = 0; i < result; ++i) {
                uint32_t global = ctx->received + (uint32_t)i;
                if (s_rx_payload[i] != (uint8_t)(global * 17U + 7U)) ++ctx->mismatches;
            }
            ctx->checksum = checksum_update(ctx->checksum, s_rx_payload, (uint32_t)result);
            ctx->received += (uint32_t)result;
            ctx->error = 0;
            BENCH_FWDGT_CTL = BENCH_FWDGT_RELOAD;
            continue;
        }
        if (result == 0) break;
        ctx->error = result;
        tal_system_sleep(5U);
    }
    ctx->done = true;
    tal_thread_delete(s_rx_thread);
    s_rx_thread = NULL;
}

static bool start_rx(int fd, uint32_t expected, rx_ctx_t *ctx)
{
    *ctx = (rx_ctx_t){.fd = fd, .expected = expected, .started_ms = bench_now_ms()};
    (void)tal_net_set_timeout(fd, 1000, TRANS_RECV);
    THREAD_CFG_T cfg = {0};
    cfg.stackDepth = 4096U;
    cfg.priority = THREAD_PRIO_2;
    cfg.thrdname = "tcp_client_rx";
    return tal_thread_create_and_start(&s_rx_thread, NULL, NULL, rx_task, ctx, &cfg) == OPRT_OK;
}

static bool run_case(const char *name, uint32_t mode, uint32_t upload_chunk,
                     uint32_t upload_gap_ms, uint32_t download_bytes,
                     uint32_t down_chunk, uint32_t down_gap_ms)
{
    g_tcp_client_bench_stage = 6U;
    TUYA_IP_ADDR_T server = tal_net_str2addr(TCP_CLIENT_BENCH_SERVER_IP);
    int fd = -1;
    int result = -1;
    uint32_t connect_deadline = bench_now_ms() + BENCH_CONNECT_RETRY_MS;
    do {
        if (fd >= 0) tal_net_close(fd);
        fd = tal_net_socket_create(PROTOCOL_TCP);
        if (fd >= 0) result = tal_net_connect(fd, server, BENCH_PORT);
        ++g_tcp_client_bench_connect_attempts;
        g_tcp_client_bench_stage_ret = result;
        if (result >= 0) break;
        PR_WARN("CLIENT_BENCH %s connect retry result=%d", name, result);
        tal_system_sleep(1000U);
    } while ((int32_t)(connect_deadline - bench_now_ms()) > 0);
    if (result < 0 || fd < 0) {
        PR_ERR("CLIENT_BENCH %s connect failed=%d", name, result);
        if (fd >= 0) tal_net_close(fd);
        return false;
    }
    if (tal_net_set_timeout(fd, BENCH_RECV_TIMEOUT_MS, TRANS_RECV) != OPRT_OK) {
        tal_net_close(fd);
        return false;
    }

    uint32_t hello[6] = {BENCH_MAGIC, mode, BENCH_UPLOAD_BYTES, download_bytes,
                         upload_chunk, down_chunk};
    uint32_t ack[6] = {0};
    if (send_frame(fd, (const uint8_t *)hello, sizeof(hello), NULL) != (int)sizeof(hello) ||
        recv_exact(fd, ack, sizeof(ack)) != (int)sizeof(ack) ||
        ack[0] != BENCH_MAGIC || ack[1] != mode ||
        ack[2] != BENCH_UPLOAD_BYTES || ack[3] != download_bytes) {
        PR_ERR("CLIENT_BENCH %s handshake failed", name);
        tal_net_close(fd);
        return false;
    }

    rx_ctx_t rx = {0};
    bool rx_started = false;
    if (download_bytes) {
        rx_started = start_rx(fd, download_bytes, &rx);
        if (!rx_started) {
            PR_ERR("CLIENT_BENCH %s rx thread failed", name);
            tal_net_close(fd);
            return false;
        }
    }

    tx_stats_t stats = {0};
    uint32_t tx_start = bench_now_ms();
    uint32_t sent = 0U;
    bool ok = true;
    while (sent < BENCH_UPLOAD_BYTES) {
        if (rx_started && rx.done && rx.received != rx.expected) {
            ok = false;
            break;
        }
        uint32_t chunk = BENCH_UPLOAD_BYTES - sent;
        if (chunk > upload_chunk) chunk = upload_chunk;
        int tx = send_frame(fd, s_tx_payload, chunk, &stats);
        if (tx != (int)chunk) {
            PR_ERR("CLIENT_BENCH %s tx failed ret=%d sent=%u", name, tx, sent);
            ok = false;
            break;
        }
        sent += chunk;
        BENCH_FWDGT_CTL = BENCH_FWDGT_RELOAD;
        if (upload_gap_ms && sent < BENCH_UPLOAD_BYTES) tal_system_sleep(upload_gap_ms);
    }
    if (ok && send_frame(fd, s_tx_payload, BENCH_CONTROL_LEN, &stats) != (int)BENCH_CONTROL_LEN) {
        ok = false;
    }
    uint32_t tx_elapsed = bench_now_ms() - tx_start;

    uint32_t tx_bytes = sent + (ok ? BENCH_CONTROL_LEN : 0U);
    if (!ok) rx.cancel = true;
    /* The worker owns the receive side and references this stack frame until done. */
    while (rx_started && !rx.done) {
        tal_system_sleep(20U);
        BENCH_FWDGT_CTL = BENCH_FWDGT_RELOAD;
    }
    uint32_t final_ack = 0U;
    if (!ok || (rx_started && rx.received != rx.expected) ||
        tal_net_set_timeout(fd, BENCH_RECV_TIMEOUT_MS, TRANS_RECV) != OPRT_OK ||
        recv_exact(fd, &final_ack, sizeof(final_ack)) != (int)sizeof(final_ack) || final_ack != BENCH_ACK_MAGIC) {
        ok = false;
    }
    tal_net_close(fd);

    uint32_t tx_rate = tx_elapsed ? (uint32_t)(((uint64_t)tx_bytes * 1000U) / tx_elapsed) : 0U;
    uint32_t rx_elapsed = rx_started ? (rx.last_data_ms ? rx.last_data_ms - rx.started_ms : 0U) : 0U;
    uint32_t rx_rate = rx_elapsed ? (uint32_t)(((uint64_t)rx.received * 1000U) / rx_elapsed) : 0U;
    bool rx_ok = !rx_started || (rx.done && rx.received == download_bytes && rx.mismatches == 0 && rx.error == 0);
    ok = ok && rx_ok;
    PR_NOTICE("CLIENT_BENCH mode=%s tx=%u/%u tx_rate=%uB/s calls=%u backpressure=%u "
              "call_max=%ums over50=%u over100=%u rx=%u/%u rx_ok=%d rx_rate=%uB/s "
              "rx_max_gap=%ums rx_sum=%08x tx_err=%d",
              name, tx_bytes, BENCH_UPLOAD_BYTES + BENCH_CONTROL_LEN,
              tx_rate, stats.calls, stats.backpressure, stats.max_ms,
              stats.over_50ms, stats.over_100ms, rx.received, download_bytes,
              rx_ok, rx_rate, rx.max_gap_ms, rx.checksum, ok ? 0 : -1);
    return ok;
}

static void client_bench_task(void *arg)
{
    (void)arg;
    g_tcp_client_bench_stage = 1U;
    NW_IP_S ip = {0};
    OPERATE_RET result = tal_network_card_init();
    g_tcp_client_bench_stage = 2U;
    g_tcp_client_bench_stage_ret = result;
    if (result != OPRT_OK) goto exit;
    tal_system_sleep(3000U);
    g_tcp_client_bench_stage = 3U;
    for (uint32_t attempt = 1U; attempt <= 3U; ++attempt) {
        result = tal_wifi_init(wifi_event);
        g_tcp_client_bench_stage_ret = result;
        if (result == OPRT_OK) break;
        PR_WARN("tcp_client_bench wifi_init attempt=%u/3 ret=%d", attempt, result);
        tal_system_sleep(1500U);
    }
    if (result != OPRT_OK) goto exit;
    (void)tal_wifi_set_work_mode(WWM_STATION);
    result = tal_wifi_station_connect((int8_t *)TCP_CLIENT_BENCH_WIFI_SSID,
                                      (int8_t *)TCP_CLIENT_BENCH_WIFI_PASSWORD);
    g_tcp_client_bench_stage = 4U;
    g_tcp_client_bench_stage_ret = result;
    if (result != OPRT_OK) goto exit;
    (void)tal_wifi_get_ip(WF_STATION, &ip);
    PR_NOTICE("tcp_client_bench ready ip=%s server=%s:%u", ip.ip,
              TCP_CLIENT_BENCH_SERVER_IP, BENCH_PORT);
    g_tcp_client_bench_stage = 5U;

    for (uint32_t i = 0U; i < sizeof(s_tx_payload); ++i) {
        s_tx_payload[i] = (uint8_t)(i * 31U + 7U);
    }

    bool a = run_case("steady-upload", BENCH_MODE_UPLOAD, 2560U, 80U, 0U, 0U, 0U);
    bool b = run_case("max-upload", BENCH_MODE_UPLOAD, 4096U, 0U, 0U, 0U, 0U);
    bool c = run_case("full-duplex", BENCH_MODE_FULL, 2560U, 80U,
                      BENCH_DOWNLOAD_BYTES, 1024U, 128U);
    result = (a && b && c) ? OPRT_OK : -1;
    g_tcp_client_bench_stage_ret = result;
    PR_NOTICE("CLIENT_BENCH_RESULT steady=%s max=%s full=%s",
              a ? "PASS" : "FAIL", b ? "PASS" : "FAIL", c ? "PASS" : "FAIL");
exit:
    PR_NOTICE("tcp_client_bench stopped result=%d", result);
    for (;;) tal_system_sleep(1000U);
}

static THREAD_HANDLE s_bench_thread;

void tuya_app_main(void)
{
    tal_log_init(TAL_LOG_LEVEL_DEBUG, 1024, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    THREAD_CFG_T cfg = {0};
    cfg.stackDepth = 8192U;
    cfg.priority = THREAD_PRIO_1;
    cfg.thrdname = "tcp_client_bench";
    if (tal_thread_create_and_start(&s_bench_thread, NULL, NULL, client_bench_task,
                                    NULL, &cfg) != OPRT_OK) {
        PR_ERR("tcp_client_bench thread create failed");
    }
}
