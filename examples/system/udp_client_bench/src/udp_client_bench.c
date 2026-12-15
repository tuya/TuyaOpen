/**
 * @file udp_client_bench.c
 * @brief Board-as-client UDP throughput diagnostic against a PC server.
 */
#include "tal_api.h"
#include "tal_network.h"
#include "tal_network_register.h"
#include "tal_wifi.h"
#include "tkl_output.h"
#if UDP_CLIENT_BENCH_DISABLE_BLE
#include "at_device.h"
#endif

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef UDP_CLIENT_BENCH_SERVER_IP
#define UDP_CLIENT_BENCH_SERVER_IP ""
#endif
#ifndef UDP_CLIENT_BENCH_WIFI_SSID
#define UDP_CLIENT_BENCH_WIFI_SSID ""
#endif
#ifndef UDP_CLIENT_BENCH_WIFI_PASSWORD
#define UDP_CLIENT_BENCH_WIFI_PASSWORD ""
#endif
#ifndef UDP_CLIENT_BENCH_DISABLE_BLE
#define UDP_CLIENT_BENCH_DISABLE_BLE 0
#endif

#define UDP_BENCH_PORT         9001U
#define UDP_BENCH_TOTAL_BYTES  (1024U * 1024U)
#define UDP_BENCH_CHUNK        1024U
#define UDP_BENCH_MAGIC        0x55445042U
#define UDP_BENCH_END_MAGIC    0x454E4455U
#define UDP_BENCH_FWDGT_CTL    (*(volatile uint32_t *)0x58004800U)
#define UDP_BENCH_FWDGT_RELOAD 0xAAAAU

static uint8_t s_payload[UDP_BENCH_CHUNK];

static void wifi_event(WF_EVENT_E event, void *arg)
{
    (void)arg;
    PR_INFO("udp_client_bench wifi event=%d", event);
}

static uint32_t bench_now_ms(void)
{
    return tal_system_get_millisecond();
}

#if UDP_CLIENT_BENCH_DISABLE_BLE
static void disable_ble(void)
{
    char reply[256] = {0};
    for (unsigned attempt = 0U; attempt < 3U; ++attempt) {
        at_result_t result = AT_RESULT_NONE;
        at_request_t req = {
            .command = "AT+BLEDISABLE",
            .command_length = sizeof("AT+BLEDISABLE") - 1U,
            .reply = reply,
            .reply_capacity = sizeof(reply),
            .timeout_ms = 5000U,
        };
        int rc = at_device_execute(&req, &result);
        PR_NOTICE("UDP_BENCH BLE_DISABLE attempt=%u rc=%d result=%d reply=%s",
                  attempt + 1U, rc, (int)result, reply);
        if (rc == AT_STATUS_OK && result == AT_RESULT_OK) {
            return;
        }
        tal_system_sleep(500U);
    }
}
#endif

static void put_u32(uint8_t *data, uint32_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8U);
    data[2] = (uint8_t)(value >> 16U);
    data[3] = (uint8_t)(value >> 24U);
}

static bool send_datagram(int fd, TUYA_IP_ADDR_T server, const uint8_t *data, uint32_t len,
                          uint32_t *retries)
{
    uint32_t deadline = bench_now_ms() + 10000U;
    for (;;) {
        int sent = tal_net_send_to(fd, data, len, server, UDP_BENCH_PORT);
        if (sent == (int)len) {
            return true;
        }
        if (sent == UNW_EAGAIN || sent == UNW_EWOULDBLOCK ||
            sent == UNW_ENOMEM || sent == UNW_ENOBUFS) {
            ++(*retries);
            if ((int32_t)(deadline - bench_now_ms()) <= 0) {
                return false;
            }
            tal_system_sleep(5U);
            continue;
        }
        PR_ERR("UDP_BENCH send failed ret=%d len=%u", sent, (unsigned)len);
        return false;
    }
}

static void udp_bench_task(void *arg)
{
    (void)arg;
    NW_IP_S ip = {0};
    OPERATE_RET result = tal_network_card_init();
    if (result != OPRT_OK) {
        PR_ERR("UDP_BENCH network_card_init failed=%d", result);
        goto exit;
    }
#if UDP_CLIENT_BENCH_DISABLE_BLE
    disable_ble();
#endif
    tal_system_sleep(3000U);

    result = tal_wifi_init(wifi_event);
    if (result != OPRT_OK) {
        PR_ERR("UDP_BENCH wifi_init failed=%d", result);
        goto exit;
    }
    (void)tal_wifi_set_work_mode(WWM_STATION);
    result = tal_wifi_station_connect((int8_t *)UDP_CLIENT_BENCH_WIFI_SSID,
                                      (int8_t *)UDP_CLIENT_BENCH_WIFI_PASSWORD);
    if (result != OPRT_OK) {
        PR_ERR("UDP_BENCH wifi connect failed=%d", result);
        goto exit;
    }
    (void)tal_wifi_get_ip(WF_STATION, &ip);
    PR_NOTICE("UDP_BENCH ready ip=%s server=%s:%u", ip.ip,
              UDP_CLIENT_BENCH_SERVER_IP, UDP_BENCH_PORT);

    for (uint32_t i = 0U; i < sizeof(s_payload); ++i) {
        s_payload[i] = (uint8_t)(i * 31U + 7U);
    }
    TUYA_IP_ADDR_T server = tal_net_str2addr(UDP_CLIENT_BENCH_SERVER_IP);
    int fd = tal_net_socket_create(PROTOCOL_UDP);
    if (fd < 0) {
        PR_ERR("UDP_BENCH socket_create failed=%d", fd);
        goto exit;
    }
    (void)tal_net_set_timeout(fd, 10000, TRANS_SEND);

    uint8_t hello[16] = {0};
    put_u32(hello + 0, UDP_BENCH_MAGIC);
    put_u32(hello + 4, UDP_BENCH_TOTAL_BYTES);
    put_u32(hello + 8, UDP_BENCH_CHUNK);
    put_u32(hello + 12, 1U);
    uint32_t retries = 0U;
    if (!send_datagram(fd, server, hello, sizeof(hello), &retries)) {
        tal_net_close(fd);
        goto exit;
    }

    uint32_t sent = 0U;
    uint32_t seq = 0U;
    uint32_t start = bench_now_ms();
    while (sent < UDP_BENCH_TOTAL_BYTES) {
        uint32_t chunk = UDP_BENCH_TOTAL_BYTES - sent;
        if (chunk > UDP_BENCH_CHUNK) {
            chunk = UDP_BENCH_CHUNK;
        }
        put_u32(s_payload, seq);
        if (!send_datagram(fd, server, s_payload, chunk, &retries)) {
            break;
        }
        sent += chunk;
        ++seq;
        UDP_BENCH_FWDGT_CTL = UDP_BENCH_FWDGT_RELOAD;
    }
    uint32_t elapsed = bench_now_ms() - start;

    uint8_t end[12] = {0};
    put_u32(end + 0, UDP_BENCH_END_MAGIC);
    put_u32(end + 4, sent);
    put_u32(end + 8, seq);
    (void)send_datagram(fd, server, end, sizeof(end), &retries);
    tal_system_sleep(500U);
    tal_net_close(fd);

    uint32_t rate = elapsed ? (uint32_t)(((uint64_t)sent * 1000U) / elapsed) : 0U;
    PR_NOTICE("UDP_BENCH_RESULT tx=%u/%u datagrams=%u retries=%u elapsed=%ums rate=%uB/s",
              sent, UDP_BENCH_TOTAL_BYTES, seq, retries, elapsed, rate);
exit:
    PR_NOTICE("udp_client_bench stopped result=%d", result);
    for (;;) {
        tal_system_sleep(1000U);
    }
}

static THREAD_HANDLE s_bench_thread;

void tuya_app_main(void)
{
    THREAD_CFG_T cfg = {0};
    cfg.stackDepth = 8192U;
    cfg.priority = THREAD_PRIO_1;
    cfg.thrdname = "udp_client_bench";
    if (tal_thread_create_and_start(&s_bench_thread, NULL, NULL, udp_bench_task,
                                    NULL, &cfg) != OPRT_OK) {
        PR_ERR("udp_client_bench thread create failed");
    }
}
