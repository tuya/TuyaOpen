/**
 * @file http_throughput_bench.c
 * @brief TuyaOpen HTTP client throughput benchmark for Desk Buddy.
 */

#include "tuya_cloud_types.h"
#include "http_client_interface.h"
#include "tal_api.h"
#include "tkl_output.h"
#include "netmgr.h"
#include "netconn_wifi.h"
#include "tal_cli.h"
#include "tal_wifi.h"

#include <stdio.h>
#include <string.h>

#define HTTP_BENCH_HOST          "httpbin.org"
#define HTTP_BENCH_UPLOAD_PATH   "/response-headers?X-Bench=1"
#define HTTP_BENCH_TIMEOUT_MS    30000U
#define HTTP_BENCH_DEFAULT_ROUNDS 5U
#define HTTP_BENCH_DEFAULT_UPLOAD (64U * 1024U)
#define HTTP_BENCH_DEFAULT_DOWNLOAD (64U * 1024U)
#define HTTP_BENCH_MAX_SIZE      (512U * 1024U)

typedef struct {
    uint32_t rounds;
    uint32_t upload_bytes;
    uint32_t download_bytes;
} http_bench_config_t;

static volatile bool s_http_bench_busy;
static volatile bool s_http_bench_link_up;
static THREAD_HANDLE s_http_bench_thread;
static http_bench_config_t s_http_bench_config;
static char s_http_bench_ssid[33];
static char s_http_bench_password[65];

static uint32_t rate_kib_s(uint64_t bytes, uint32_t elapsed_ms)
{
    if (!elapsed_ms) return 0U;
    return (uint32_t)((bytes * 1000U) / ((uint64_t)elapsed_ms * 1024U));
}

static uint32_t rate_mbps_x100(uint64_t bytes, uint32_t elapsed_ms)
{
    if (!elapsed_ms) return 0U;
    return (uint32_t)((bytes * 8U * 1000U * 100U) / ((uint64_t)elapsed_ms * 1000000U));
}

static bool http_bench_upload(uint8_t *body, uint32_t length, uint32_t *elapsed_ms, uint16_t *status)
{
    http_client_header_t headers[] = {
        {.key = "Content-Type", .value = "application/octet-stream"},
    };
    http_client_response_t response = {0};
    SYS_TIME_T started = tal_system_get_millisecond();
    http_client_status_t result = http_client_request(
        &(const http_client_request_t){
            .host = HTTP_BENCH_HOST,
            .method = "POST",
            .path = HTTP_BENCH_UPLOAD_PATH,
            .headers = headers,
            .headers_count = sizeof(headers) / sizeof(headers[0]),
            .body = body,
            .body_length = length,
            .timeout_ms = HTTP_BENCH_TIMEOUT_MS,
        },
        &response);
    *elapsed_ms = (uint32_t)(tal_system_get_millisecond() - started);
    *status = response.status_code;
    bool ok = result == HTTP_CLIENT_SUCCESS && response.status_code == 200U;
    http_client_free(&response);
    return ok;
}

static bool http_bench_download(uint32_t length, uint32_t *elapsed_ms, uint16_t *status, size_t *received)
{
    char path[64];
    if (snprintf(path, sizeof(path), "/bytes/%u", (unsigned)length) >= (int)sizeof(path)) return false;
    http_client_response_t response = {0};
    SYS_TIME_T started = tal_system_get_millisecond();
    http_client_status_t result = http_client_request(
        &(const http_client_request_t){
            .host = HTTP_BENCH_HOST,
            .method = "GET",
            .path = path,
            .body = (const uint8_t *)"",
            .body_length = 0U,
            .timeout_ms = HTTP_BENCH_TIMEOUT_MS,
        },
        &response);
    *elapsed_ms = (uint32_t)(tal_system_get_millisecond() - started);
    *status = response.status_code;
    *received = response.body_length;
    bool ok = result == HTTP_CLIENT_SUCCESS && response.status_code == 200U &&
              response.body_length == length;
    http_client_free(&response);
    return ok;
}

static void http_bench_task(void *argument)
{
    const http_bench_config_t *cfg = argument;
    uint8_t *upload = tal_malloc(cfg->upload_bytes);
    if (!upload) {
        PR_ERR("HTTP_BENCH malloc upload=%u failed free_heap=%d", (unsigned)cfg->upload_bytes,
               tal_system_get_free_heap_size());
        s_http_bench_busy = false;
        tal_thread_delete(s_http_bench_thread);
        s_http_bench_thread = NULL;
        return;
    }
    for (uint32_t i = 0; i < cfg->upload_bytes; ++i) upload[i] = (uint8_t)(i * 31U + 7U);

    PR_NOTICE("HTTP_BENCH_START rounds=%u upload=%u download=%u host=%s heap=%d",
              (unsigned)cfg->rounds, (unsigned)cfg->upload_bytes, (unsigned)cfg->download_bytes,
              HTTP_BENCH_HOST, tal_system_get_free_heap_size());

    uint32_t up_pass = 0U, up_fail = 0U, down_pass = 0U, down_fail = 0U;
    uint64_t up_bytes = 0U, down_bytes = 0U;
    uint64_t up_ms = 0U, down_ms = 0U;

    for (uint32_t round = 1U; round <= cfg->rounds; ++round) {
        uint32_t elapsed = 0U;
        uint16_t status = 0U;
        bool up_ok = http_bench_upload(upload, cfg->upload_bytes, &elapsed, &status);
        if (up_ok) {
            ++up_pass;
            up_bytes += cfg->upload_bytes;
            up_ms += elapsed;
        } else {
            ++up_fail;
        }
        PR_NOTICE("HTTP_BENCH_UP round=%u bytes=%u ms=%u kibs=%u mbps=%u.%02u status=%u %s",
                  (unsigned)round, (unsigned)cfg->upload_bytes, (unsigned)elapsed,
                  (unsigned)rate_kib_s(cfg->upload_bytes, elapsed),
                  (unsigned)(rate_mbps_x100(cfg->upload_bytes, elapsed) / 100U),
                  (unsigned)(rate_mbps_x100(cfg->upload_bytes, elapsed) % 100U),
                  (unsigned)status, up_ok ? "PASS" : "FAIL");

        size_t received = 0U;
        bool down_ok = http_bench_download(cfg->download_bytes, &elapsed, &status, &received);
        if (down_ok) {
            ++down_pass;
            down_bytes += received;
            down_ms += elapsed;
        } else {
            ++down_fail;
        }
        PR_NOTICE("HTTP_BENCH_DOWN round=%u bytes=%u rx=%u ms=%u kibs=%u mbps=%u.%02u status=%u %s",
                  (unsigned)round, (unsigned)cfg->download_bytes, (unsigned)received, (unsigned)elapsed,
                  (unsigned)rate_kib_s(received, elapsed),
                  (unsigned)(rate_mbps_x100(received, elapsed) / 100U),
                  (unsigned)(rate_mbps_x100(received, elapsed) % 100U),
                  (unsigned)status, down_ok ? "PASS" : "FAIL");
    }

    uint32_t up_avg = rate_kib_s(up_bytes, (uint32_t)up_ms);
    uint32_t down_avg = rate_kib_s(down_bytes, (uint32_t)down_ms);
    PR_NOTICE("HTTP_BENCH_RESULT rounds=%u up_pass=%u up_fail=%u up_bytes=%llu up_ms=%llu up_kibs=%u "
              "up_mbps=%u.%02u down_pass=%u down_fail=%u down_bytes=%llu down_ms=%llu down_kibs=%u "
              "down_mbps=%u.%02u heap_end=%d",
              (unsigned)cfg->rounds, (unsigned)up_pass, (unsigned)up_fail,
              (unsigned long long)up_bytes, (unsigned long long)up_ms, (unsigned)up_avg,
              (unsigned)(rate_mbps_x100(up_bytes, (uint32_t)up_ms) / 100U),
              (unsigned)(rate_mbps_x100(up_bytes, (uint32_t)up_ms) % 100U),
              (unsigned)down_pass, (unsigned)down_fail,
              (unsigned long long)down_bytes, (unsigned long long)down_ms, (unsigned)down_avg,
              (unsigned)(rate_mbps_x100(down_bytes, (uint32_t)down_ms) / 100U),
              (unsigned)(rate_mbps_x100(down_bytes, (uint32_t)down_ms) % 100U),
              tal_system_get_free_heap_size());

    tal_free(upload);
    s_http_bench_busy = false;
    tal_thread_delete(s_http_bench_thread);
    s_http_bench_thread = NULL;
}

static bool parse_u32(const char *text, uint32_t *value)
{
    uint32_t result = 0U;
    if (!text || !*text || !value) return false;
    for (const char *p = text; *p; ++p) {
        if (*p < '0' || *p > '9' || result > (UINT32_MAX - (uint32_t)(*p - '0')) / 10U) return false;
        result = result * 10U + (uint32_t)(*p - '0');
    }
    *value = result;
    return true;
}

static void http_bench_cmd(int argc, char **argv)
{
    if (s_http_bench_busy) {
        PR_WARN("HTTP_BENCH busy");
        return;
    }
    if (!s_http_bench_link_up) {
        PR_WARN("HTTP_BENCH link is down");
        return;
    }
    http_bench_config_t cfg = {
        .rounds = HTTP_BENCH_DEFAULT_ROUNDS,
        .upload_bytes = HTTP_BENCH_DEFAULT_UPLOAD,
        .download_bytes = HTTP_BENCH_DEFAULT_DOWNLOAD,
    };
    if (argc > 4) {
        PR_WARN("usage: http_bench [rounds] [upload_kb] [download_kb]");
        return;
    }
    uint32_t rounds = cfg.rounds, up_kb = cfg.upload_bytes / 1024U, down_kb = cfg.download_bytes / 1024U;
    if ((argc >= 2 && !parse_u32(argv[1], &rounds)) ||
        (argc >= 3 && !parse_u32(argv[2], &up_kb)) ||
        (argc >= 4 && !parse_u32(argv[3], &down_kb)) ||
        rounds == 0U || rounds > 100U || up_kb == 0U || down_kb == 0U ||
        up_kb > HTTP_BENCH_MAX_SIZE / 1024U || down_kb > HTTP_BENCH_MAX_SIZE / 1024U) {
        PR_WARN("usage: http_bench [rounds<=100] [upload_kb<=512] [download_kb<=512]");
        return;
    }
    cfg.rounds = rounds;
    cfg.upload_bytes = up_kb * 1024U;
    cfg.download_bytes = down_kb * 1024U;
    s_http_bench_config = cfg;
    s_http_bench_busy = true;
    THREAD_CFG_T thread = {0};
    thread.stackDepth = 8192U;
    thread.priority = THREAD_PRIO_2;
    thread.thrdname = "http_bench";
    if (tal_thread_create_and_start(&s_http_bench_thread, NULL, NULL, http_bench_task, &s_http_bench_config,
                                    &thread) != OPRT_OK) {
        s_http_bench_busy = false;
        PR_ERR("HTTP_BENCH task create failed");
    }
}

static const cli_cmd_t s_http_bench_cmd = {
    .name = "http_bench",
    .func = http_bench_cmd,
    .help = "HTTP throughput: [rounds] [upload_kb] [download_kb]",
};

static void http_bench_wifi_join_cmd(int argc, char **argv)
{
    if (argc != 3 || strlen(argv[1]) > 32U || strlen(argv[2]) > 64U ||
        strpbrk(argv[1], "\"\\\r\n") || strpbrk(argv[2], "\"\\\r\n")) {
        PR_WARN("usage: wifi_join <ssid> <password>");
        return;
    }
    memset(s_http_bench_ssid, 0, sizeof(s_http_bench_ssid));
    memset(s_http_bench_password, 0, sizeof(s_http_bench_password));
    strncpy(s_http_bench_ssid, argv[1], sizeof(s_http_bench_ssid) - 1U);
    strncpy(s_http_bench_password, argv[2], sizeof(s_http_bench_password) - 1U);
    s_http_bench_link_up = false;
    netconn_wifi_info_t wifi = {0};
    strncpy(wifi.ssid, s_http_bench_ssid, sizeof(wifi.ssid) - 1U);
    strncpy(wifi.pswd, s_http_bench_password, sizeof(wifi.pswd) - 1U);
    PR_NOTICE("WIFI_JOIN requested ssid=%s", s_http_bench_ssid);
    netmgr_conn_set(NETCONN_WIFI, NETCONN_CMD_SSID_PSWD, &wifi);
}

static const cli_cmd_t s_http_bench_wifi_cmd = {
    .name = "wifi_join",
    .func = http_bench_wifi_join_cmd,
    .help = "wifi_join <ssid> <password>",
};

static void http_bench_wifi_scan_cmd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    AP_IF_S *aps = NULL;
    uint32_t count = 0U;
    OPERATE_RET result = tal_wifi_all_ap_scan(&aps, &count);
    PR_NOTICE("WIFI_SCAN result=%d count=%u", result, (unsigned)count);
    if (result != OPRT_OK || !aps) return;
    for (uint32_t i = 0U; i < count; ++i) {
        PR_NOTICE("WIFI_AP index=%u ssid=%s channel=%u rssi=%d security=%u",
                  (unsigned)i, aps[i].ssid, (unsigned)aps[i].channel, (int)aps[i].rssi,
                  (unsigned)aps[i].security);
    }
    tal_wifi_release_ap(aps);
}

static const cli_cmd_t s_http_bench_scan_cmd = {
    .name = "wifi_scan",
    .func = http_bench_wifi_scan_cmd,
    .help = "Scan 2.4GHz APs",
};

static OPERATE_RET http_bench_link_cb(void *data)
{
    netmgr_status_e status = *((netmgr_status_e *)data);
    s_http_bench_link_up = status == NETMGR_LINK_UP || status == NETMGR_LINK_UP_SWITH;
    PR_NOTICE("HTTP_BENCH_LINK status=%d up=%d", (int)status, s_http_bench_link_up ? 1 : 0);
    return OPRT_OK;
}

void user_main(void)
{
    tal_log_init(TAL_LOG_LEVEL_DEBUG, 1024, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    PR_NOTICE("HTTP_BENCH project=%s version=%s", PROJECT_NAME, PROJECT_VERSION);

    tal_kv_init(&(tal_kv_cfg_t){.seed = "httpbenchseed123", .key = "httpbenchkey456"});
    tal_sw_timer_init();
    tal_workq_init();
    tal_cli_init();
    tal_cli_cmd_register(&s_http_bench_cmd, 1U);
    tal_cli_cmd_register(&s_http_bench_wifi_cmd, 1U);
    tal_cli_cmd_register(&s_http_bench_scan_cmd, 1U);
    tal_event_subscribe(EVENT_LINK_STATUS_CHG, "http_bench", http_bench_link_cb, SUBSCRIBE_TYPE_NORMAL);

#if defined(ENABLE_LIBLWIP) && (ENABLE_LIBLWIP == 1)
    TUYA_LwIP_Init();
#endif
    netmgr_init(NETCONN_WIFI);
}

#if OPERATING_SYSTEM == SYSTEM_LINUX
void main(void)
{
    user_main();
    while (1) tal_system_sleep(500U);
}
#else
static THREAD_HANDLE s_app_thread;

static void http_bench_app_thread(void *arg)
{
    (void)arg;
    user_main();
    tal_thread_delete(s_app_thread);
    s_app_thread = NULL;
}

void tuya_app_main(void)
{
    THREAD_CFG_T thread = {0};
    thread.stackDepth = 8192U;
    thread.priority = THREAD_PRIO_1;
    thread.thrdname = "http_bench_app";
    tal_thread_create_and_start(&s_app_thread, NULL, NULL, http_bench_app_thread, NULL, &thread);
}
#endif
