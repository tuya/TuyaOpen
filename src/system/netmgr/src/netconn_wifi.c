/**
 * @file netconn_wifi.c
 * @brief Implementation of WiFi network connection management for Tuya IoT devices.
 *
 * This file provides functions and structures to manage WiFi network connections,
 * including connection, disconnection, configuration, and event handling.
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 *
 * 2025-07-11   yangjie     Adjust WiFi priority
 *
 */

#include "netconn_wifi.h"
#include "tal_api.h"
#include "dev_evt.h"
#include "cJSON.h"
#include "ap_netcfg.h"
#include "tuya_lan.h"

/* [交付仓适配] 旧 tal_network_register.h（注册制多网络卡）已被 core 的
 * tal_network.h（ops 卡模型，平台提供唯一卡）取代 */
#include "tal_network.h"

#ifdef ENABLE_BLUETOOTH
#include "ble_mgr.h"
#include "ble_netcfg.h"
#include "tuya_ble_service.h"
#endif

#ifdef ENABLE_WIFI_BACKUP
#include "tuya_wifi_backup.h"
#endif

typedef enum {
    NETCONN_WIFI_MSG_CONNECT,
    NETCONN_WIFI_MSG_DISCONNECT,
    NETCONN_WIFI_MSG_SCAN,
} netmgr_wifi_msg_type_t;

typedef struct {
    int                 type;
    netmgr_conn_wifi_t *handle;
} netmgr_wifi_msg_t;

netmgr_conn_wifi_t s_netmgr_wifi = {
    .base =
        {
            .pri    = 1,
            .type   = NETCONN_WIFI,
            .status = NETMGR_LINK_DOWN,
            .open   = netconn_wifi_open,
            .close  = netconn_wifi_close,
            .get    = netconn_wifi_get,
            .set    = netconn_wifi_set,
        },
    .ccode = {"CN"},
    .conn =
        {
            .table_size = NETCONN_WIFI_CONN_TABLE,
            .table      = {1, 3, 5, 10, 15, 20},
        },
};

static void __netconn_wifi_connect_process(void *msg)
{
    netmgr_wifi_msg_t  *wifi_msg = (netmgr_wifi_msg_t *)msg;
    netmgr_conn_wifi_t *wifi     = wifi_msg->handle;

    switch (wifi_msg->type) {
    case NETCONN_WIFI_MSG_CONNECT:
        PR_DEBUG("wifi connnet %s", wifi->conn.wifi_conn_info.ssid);
        tal_wifi_station_disconnect();
        tal_sw_timer_start(wifi->conn.timer, WIFI_CONN_TIMEOUT_MAX * 1000, TAL_TIMER_ONCE);
        wifi->conn.conn_fail_seq  = 0;
        wifi->conn.conn_fail_stat = WSS_IDLE;
        wifi->conn.conn_start_ms  = (uint32_t)tal_system_get_millisecond();
        wifi->conn.stat           = NETCONN_WIFI_CONN_CHECK;
        tal_wifi_set_work_mode(WWM_STATION);
        /* ULP: keep awake while associating; released in __netconn_wifi_event
         * (TY_LP_NETCONN also self-releases via its 3min timeout). */
        tuya_dev_evt_notify(DEV_EVT_STA_CONNECT, ACTION_BEFORE, NULL);
        tal_wifi_station_connect((int8_t *)wifi->conn.wifi_conn_info.ssid, (int8_t *)wifi->conn.wifi_conn_info.pswd);
        break;

    case NETCONN_WIFI_MSG_DISCONNECT:
        tal_sw_timer_stop(wifi->conn.timer);
        wifi->conn.count = 0;
        wifi->conn.stat  = NETCONN_WIFI_CONN_STOP;
        tal_wifi_station_disconnect();

        //! wait disconnect event
        tal_sw_timer_start(wifi->conn.timer, 1500, TAL_TIMER_ONCE);
        PR_DEBUG("auto connect stop %d", wifi->conn.stat);
        break;
    }

    tal_free(wifi_msg);
}

OPERATE_RET __netconn_wifi_connect(void)
{
    netmgr_conn_wifi_t *wifi = &s_netmgr_wifi;

    if (NETCONN_WIFI_CONN_LINKUP == wifi->conn.stat) {
        return OPRT_OK;
    }

    netmgr_wifi_msg_t *wifi_msg = tal_malloc(sizeof(netmgr_wifi_msg_t));
    if (NULL == wifi_msg) {
        return OPRT_MALLOC_FAILED;
    }
    wifi_msg->type   = NETCONN_WIFI_MSG_CONNECT;
    wifi_msg->handle = wifi;
    return tal_workq_schedule(WORKQ_SYSTEM, __netconn_wifi_connect_process, wifi_msg);
}

OPERATE_RET __netconn_wifi_disconnect(void)
{
    netmgr_conn_wifi_t *wifi = &s_netmgr_wifi;

    if (NETCONN_WIFI_CONN_STOP == wifi->conn.stat || NETCONN_WIFI_CONN_REDAY == wifi->conn.stat) {
        return OPRT_OK;
    }

    netmgr_wifi_msg_t *wifi_msg = tal_malloc(sizeof(netmgr_wifi_msg_t));
    if (NULL == wifi_msg) {
        return OPRT_MALLOC_FAILED;
    }

    wifi_msg->type   = NETCONN_WIFI_MSG_DISCONNECT;
    wifi_msg->handle = wifi;

    return tal_workq_schedule(WORKQ_SYSTEM, __netconn_wifi_connect_process, wifi_msg);
}

static netcfg_err_code_e __wifi_station_err_to_netcfg(void)
{
    WF_STATION_STAT_E stat = WSS_IDLE;

    if (OPRT_OK == tal_wifi_station_get_status(&stat)) {
        switch (stat) {
        case WSS_NO_AP_FOUND:
            return NETCFG_ERR_AP_NOT_FOUND;
        case WSS_PASSWD_WRONG:
            return NETCFG_ERR_PASSWD;
        case WSS_DHCP_FAIL:
            return NETCFG_ERR_DHCP_FAILED;
        default:
            break;
        }
    }

    return NETCFG_ERR_CANT_CONN_AP;
}

static void __netconn_wifi_event(WF_EVENT_E event, void *arg)
{
    netmgr_conn_wifi_t *wifi   = &s_netmgr_wifi;
    tuya_iot_client_t  *client = tuya_iot_client_get();

    tal_sw_timer_stop(wifi->conn.timer);
    if (event == WFE_CONNECTED) {
        PR_DEBUG("wifi connected in stat %d", wifi->conn.stat);
        wifi->conn.count          = 0;
        wifi->conn.conn_fail_seq  = 0;
        wifi->conn.conn_fail_stat = WSS_GOT_IP;
        wifi->conn.stat           = NETCONN_WIFI_CONN_LINKUP;
        wifi->base.status         = NETMGR_LINK_UP;
        if (NULL != client && !tuya_iot_activated(client)) {
            netcfg_stat_set(NETCFG_STAGE_CLOUD_ACTIVE, NETCFG_ERR_SUCC);
        }
    } else {
        /* Ignore the async disconnect event emitted while tearing down the
         * previous AP right at the start of a new connect attempt. */
        if (NETCONN_WIFI_CONN_CHECK == wifi->conn.stat &&
            (uint32_t)((uint32_t)tal_system_get_millisecond() - wifi->conn.conn_start_ms) >= 1000U) {
            WF_STATION_STAT_E st = WSS_CONN_FAIL;
            if (OPRT_OK == tal_wifi_station_get_status(&st)) {
                wifi->conn.conn_fail_stat = st;
            } else {
                wifi->conn.conn_fail_stat = WSS_CONN_FAIL;
            }
            wifi->conn.conn_fail_seq++;
        }
        //! faild or disconnect auto connect
        if (NETCONN_WIFI_CONN_LINKUP == wifi->conn.stat) {
            wifi->conn.stat = NETCONN_WIFI_CONN_REDAY;
            if (false == wifi->conn.suspend) {
                __netconn_wifi_connect();
            }
        } else if (false == wifi->conn.suspend &&
                   (NETCONN_WIFI_CONN_CHECK == wifi->conn.stat || NETCONN_WIFI_CONN_WAIT == wifi->conn.stat)) {
            tal_sw_timer_start(wifi->conn.timer, wifi->conn.table[wifi->conn.count] * 1000, TAL_TIMER_ONCE);
            if (wifi->conn.count < wifi->conn.table_size - 1) {
                wifi->conn.count++;
            }
            wifi->conn.stat = NETCONN_WIFI_CONN_WAIT;
        }

        wifi->base.status = NETMGR_LINK_DOWN;
        if (NULL != client && !tuya_iot_activated(client) && '\0' != wifi->conn.wifi_conn_info.ssid[0]) {
            netcfg_stat_set(NETCFG_STAGE_CONN_AP, __wifi_station_err_to_netcfg());
        }
    }

    /* ULP: STA connect attempt resolved (up or down) -> release keep-awake */
    tuya_dev_evt_notify(DEV_EVT_STA_CONNECT, ACTION_AFTER, NULL);

    // notify netmgr the wifi connection status changed
    if (wifi->base.event_cb) {
        wifi->base.event_cb(NETCONN_WIFI, wifi->base.status);
    }

    return;
}

static void __netconn_wifi_conn_timer(TIMER_ID timer_id, void *arg)
{
    netmgr_conn_wifi_t *wifi = (netmgr_conn_wifi_t *)arg;

    if (wifi->conn.suspend) {
        PR_DEBUG("wifi station suspended, skip auto reconnect");
        return;
    }

    PR_DEBUG("auto conn timeout cnt %d, stat %d", wifi->conn.count, wifi->conn.stat);
    if (NETCONN_WIFI_CONN_WAIT == wifi->conn.stat) {
        __netconn_wifi_connect();
        wifi->conn.stat = NETCONN_WIFI_CONN_CHECK;
    } else if (NETCONN_WIFI_CONN_STOP == wifi->conn.stat) {
        wifi->conn.stat = NETCONN_WIFI_CONN_REDAY;
    } else if (NETCONN_WIFI_CONN_CHECK == wifi->conn.stat) {
        PR_DEBUG("wifi connect wait %d-%d", wifi->conn.count, wifi->conn.table[wifi->conn.count]);
        tal_sw_timer_start(wifi->conn.timer, wifi->conn.table[wifi->conn.count] * 1000, TAL_TIMER_ONCE);
        if (wifi->conn.count < wifi->conn.table_size - 1) {
            wifi->conn.count++;
        }
        wifi->conn.stat = NETCONN_WIFI_CONN_WAIT;
    }
}

OPERATE_RET __netconn_wifi_info_set(netconn_wifi_info_t *info)
{
    char netinfo[128];
    snprintf(netinfo, sizeof(netinfo), "{\"s\":\"%s\",\"p\":\"%s\"}", info->ssid, info->pswd);

    return tal_kv_set("netinfo", (const uint8_t *)netinfo, strlen(netinfo));
}

OPERATE_RET __netconn_wifi_info_get(netconn_wifi_info_t *info)
{
    OPERATE_RET rt      = 0;
    size_t      length  = 0;
    uint8_t    *netinfo = NULL;

    TUYA_CALL_ERR_RETURN(tal_kv_get("netinfo", &netinfo, &length));

    cJSON *json = cJSON_Parse((const char *)netinfo);
    TUYA_CHECK_NULL_GOTO(json, err_exit);
    // PR_DEBUG("netinfo %s", cJSON_PrintUnformatted(json));

    cJSON *s = cJSON_GetObjectItem(json, "s");
    TUYA_CHECK_NULL_GOTO(s, err_exit);

    cJSON *p = cJSON_GetObjectItem(json, "p");
    TUYA_CHECK_NULL_GOTO(p, err_exit);

    strncpy(info->ssid, s->valuestring, sizeof(info->ssid) - 1);
    info->ssid[sizeof(info->ssid) - 1] = '\0';
    strncpy(info->pswd, p->valuestring, sizeof(info->pswd) - 1);
    info->pswd[sizeof(info->pswd) - 1] = '\0';
    cJSON_Delete(json);
    tal_kv_free(netinfo);
    return OPRT_OK;

err_exit:
    if (netinfo) {
        tal_kv_free(netinfo);
        netinfo = NULL;
    }

    if (json) {
        cJSON_Delete(json);
        json = NULL;
    }
    return OPRT_CJSON_PARSE_ERR;
}

static OPERATE_RET __netconn_wifi_info_store(const char *ssid, const char *pswd, bool persist)
{
    netmgr_conn_wifi_t *wifi = &s_netmgr_wifi;

    if (NULL == ssid || '\0' == ssid[0]) {
        return OPRT_INVALID_PARM;
    }

    memset(&wifi->conn.wifi_conn_info, 0, sizeof(wifi->conn.wifi_conn_info));
    strncpy(wifi->conn.wifi_conn_info.ssid, ssid, WIFI_SSID_LEN);
    strncpy(wifi->conn.wifi_conn_info.pswd, (NULL == pswd) ? "" : pswd, WIFI_PASSWD_LEN);

    if (persist) {
        return __netconn_wifi_info_set(&wifi->conn.wifi_conn_info);
    }

    return OPRT_OK;
}

OPERATE_RET netconn_wifi_station_info_save(const char *ssid, const char *pswd)
{
    return __netconn_wifi_info_store(ssid, pswd, true);
}

OPERATE_RET netconn_wifi_station_set(const char *ssid, const char *pswd, bool persist)
{
    OPERATE_RET rt = __netconn_wifi_info_store(ssid, pswd, persist);

    if (OPRT_OK != rt) {
        return rt;
    }

    /* __netconn_wifi_connect() bails out while the station is link up, but a
     * switch to another ap must go through even then */
    s_netmgr_wifi.conn.conn_fail_seq  = 0;
    s_netmgr_wifi.conn.conn_fail_stat = WSS_IDLE;
    s_netmgr_wifi.conn.conn_start_ms  = (uint32_t)tal_system_get_millisecond();
    s_netmgr_wifi.conn.stat           = NETCONN_WIFI_CONN_REDAY;

    return __netconn_wifi_connect();
}

uint32_t netconn_wifi_station_fail_info(WF_STATION_STAT_E *stat)
{
    if (NULL != stat) {
        *stat = s_netmgr_wifi.conn.conn_fail_stat;
    }
    return s_netmgr_wifi.conn.conn_fail_seq;
}

OPERATE_RET netconn_wifi_station_suspend(bool suspend)
{
    netmgr_conn_wifi_t *wifi = &s_netmgr_wifi;

    PR_DEBUG("wifi station %s", suspend ? "suspend" : "resume");

    wifi->conn.suspend = suspend;
    if (suspend) {
        wifi->conn.count = 0;
        tal_sw_timer_stop(wifi->conn.timer);
    }

    return OPRT_OK;
}

static OPERATE_RET __wifi_link_activete_cb(void *data)
{
    OPERATE_RET rt = OPRT_OK;

    PR_DEBUG("__wifi_link_activete_cb");
    // stop all netcfg
    rt = netcfg_stop(NETCFG_STOP_ALL_CFG_MODULE);
#if defined(ENABLE_BLUETOOTH) && (ENABLE_BLUETOOTH == 1)
    ble_netcfg_stop();
#endif

    return rt;
}

OPERATE_RET __netconn_wifi_netcfg_finish(int type, netcfg_info_t *info)
{
    netmgr_conn_wifi_t *netmgr_wifi = &s_netmgr_wifi;

    // save wifi info
    // clear first: this is a persistent global, and a shorter new SSID/pwd must
    // not leave a stale longer value behind (e.g. new "Pico" over old "Pico-Test").
    // memset also guarantees the trailing '\0' since the buffers are LEN + 1.
    memset(netmgr_wifi->conn.wifi_conn_info.ssid, 0, sizeof(netmgr_wifi->conn.wifi_conn_info.ssid));
    memset(netmgr_wifi->conn.wifi_conn_info.pswd, 0, sizeof(netmgr_wifi->conn.wifi_conn_info.pswd));
    memcpy(netmgr_wifi->conn.wifi_conn_info.ssid, info->ssid,
           info->s_len > WIFI_SSID_LEN ? WIFI_SSID_LEN : info->s_len);
    memcpy(netmgr_wifi->conn.wifi_conn_info.pswd, info->passwd,
           info->p_len > WIFI_PASSWD_LEN ? WIFI_PASSWD_LEN : info->p_len);
    __netconn_wifi_info_set(&netmgr_wifi->conn.wifi_conn_info);

    // stop all netcfg
    netcfg_stop(NETCFG_STOP_ALL_CFG_MODULE);
#if defined(ENABLE_BLUETOOTH) && (ENABLE_BLUETOOTH == 1)
    ble_netcfg_stop();
#endif

    tuya_binding_info_t binding;
    memset(&binding, 0, sizeof(tuya_binding_info_t));
    memcpy(binding.region, info->token, REGION_LEN);
    memcpy(binding.token, info->token + REGION_LEN, TOKEN_LEN);
    memcpy(binding.regist_key, info->token + REGION_LEN + TOKEN_LEN, REGIST_KEY_LEN);

    netcfg_stat_set(NETCFG_STAGE_CONN_AP, NETCFG_ERR_SUCC);
    tal_event_unsubscribe(EVENT_LINK_ACTIVATE, "wifi", __wifi_link_activete_cb);
    tal_event_publish(EVENT_LINK_ACTIVATE, &binding);
    // notify netcfg finished and save
    __netconn_wifi_connect();

    return OPRT_OK;
}

#ifdef ENABLE_BLUETOOTH
/**
 * @brief Bridge the core BLE netcfg payload into the WiFi netcfg finish path.
 *
 * core's ble_netcfg is self-contained (tuya_ble_init -> ble_netcfg_start(cb));
 * it is not registered in the old netcfg framework.
 */
static int __netconn_wifi_ble_netcfg_finish(ble_netcfg_info_t *info)
{
    netcfg_info_t netcfg_info = {0};

    if (NULL == info) {
        return OPRT_INVALID_PARM;
    }

    memcpy(netcfg_info.ssid, info->ssid, sizeof(netcfg_info.ssid));
    netcfg_info.s_len = info->s_len;
    memcpy(netcfg_info.passwd, info->passwd, sizeof(netcfg_info.passwd));
    netcfg_info.p_len = info->p_len;
    memcpy(netcfg_info.token, info->token, sizeof(netcfg_info.token));
    netcfg_info.t_len = info->t_len;

    ble_netcfg_stop();
    return __netconn_wifi_netcfg_finish(NETCFG_TUYA_BLE, &netcfg_info);
}
#endif

int __netconn_activate_token_get(tuya_iot_config_t *config)
{
    int rt = OPRT_OK;

    netmgr_conn_wifi_t *netmgr_wifi = &s_netmgr_wifi;
    netmgr_wifi->netcfg.uuid        = (char *)config->uuid;
    netmgr_wifi->netcfg.pincode     = (char *)config->pincode;

    TUYA_CALL_ERR_LOG(
        tal_event_subscribe(EVENT_LINK_ACTIVATE, "wifi", __wifi_link_activete_cb, SUBSCRIBE_TYPE_ONETIME));

    // init netcfg
    netcfg_init();
    /* [交付仓适配] 旧卡类型查询（tal_network_card_get_active_type / AT_MODEM 判断）
     * 已随 C2 移除：新模型平台只有一张网络卡 */
    if (netmgr_wifi->netcfg.type & TUYA_NETMGR_NETCFG_AP) {
        ap_netcfg_init(&netmgr_wifi->netcfg);
        netcfg_start(NETCFG_TUYA_WIFI_AP, __netconn_wifi_netcfg_finish, NULL);
    }

#ifdef ENABLE_BLUETOOTH
    if (netmgr_wifi->netcfg.type & TUYA_NETMGR_NETCFG_BLE) {
        int ble_rt = ble_netcfg_start(__netconn_wifi_ble_netcfg_finish);
        if (OPRT_OK != ble_rt) {
            PR_ERR("ble netcfg start failed: %d", ble_rt);
        }
    }
#endif

    return rt;
}

static OPERATE_RET __wifi_mqtt_connected_cb(void *data)
{
    (void)data;
    netcfg_stat_set(NETCFG_STAGE_CLOUD_ACTIVE, NETCFG_ERR_GW_ACTIVE_SUCCESS);
    return OPRT_OK;
}

static OPERATE_RET __wifi_reset_event_cb(void *data)
{
    OPERATE_RET rt = OPRT_OK;

    tuya_iot_client_t  *client      = (tuya_iot_client_t *)data;
    netmgr_conn_wifi_t *netmgr_wifi = &s_netmgr_wifi;

    PR_DEBUG("__wifi_reset_event_cb");
    netcfg_stat_set(NETCFG_STAGE_NETCFG, NETCFG_ERR_SUCC);
    tal_sw_timer_stop(netmgr_wifi->conn.timer);
    netmgr_wifi->conn.stat = NETCONN_WIFI_CONN_STOP;
    rt                     = tal_wifi_station_disconnect();
    if (client->is_activated) {
        tal_kv_del("netinfo");
        memset(&netmgr_wifi->conn.wifi_conn_info, 0, sizeof(netmgr_wifi->conn.wifi_conn_info));
    } else {
        // stop all netcfg
        rt = netcfg_stop(NETCFG_STOP_ALL_CFG_MODULE);
#if defined(ENABLE_BLUETOOTH) && (ENABLE_BLUETOOTH == 1)
        ble_netcfg_stop();
#endif
    }

    return rt;
}

/**
 * @brief Opens a WiFi network connection.
 *
 * This function is used to open a WiFi network connection using the provided
 * configuration.
 *
 * @param config A pointer to the configuration data for the WiFi network.
 * @return An `OPERATE_RET` value indicating the success or failure of the
 * operation.
 */
OPERATE_RET netconn_wifi_open(void *config)
{
    netmgr_conn_wifi_t *netmgr_wifi = &s_netmgr_wifi;
    OPERATE_RET         rt          = OPRT_OK;

    // init
    TUYA_CALL_ERR_RETURN(tal_wifi_init(__netconn_wifi_event));
    TUYA_CALL_ERR_RETURN(tal_wifi_set_country_code(netmgr_wifi->ccode));

    // create a connect timer --- it will triggered by netcfg or set ssid&pswd
    TUYA_CALL_ERR_RETURN(tal_sw_timer_create(__netconn_wifi_conn_timer, netmgr_wifi, &netmgr_wifi->conn.timer));
    TUYA_CALL_ERR_RETURN(tal_event_subscribe(EVENT_RESET, "wifi", __wifi_reset_event_cb, SUBSCRIBE_TYPE_NORMAL));
    TUYA_CALL_ERR_RETURN(
        tal_event_subscribe(EVENT_MQTT_CONNECTED, "wifi_stat", __wifi_mqtt_connected_cb, SUBSCRIBE_TYPE_NORMAL));

    tuya_iot_client_t *client = tuya_iot_client_get();
    if (client->is_activated) {
        tal_wifi_lp_disable();
        __netconn_wifi_info_get(&netmgr_wifi->conn.wifi_conn_info);
        __netconn_wifi_connect();
    }

#ifdef ENABLE_WIFI_BACKUP
    /* after the normal connect path, so the backup list only takes over when the
     * device really has no network of its own */
    tuya_wifi_backup_init();
#endif

    return rt;
}

/**
 * @brief Closes the WiFi network connection.
 *
 * This function is used to close the WiFi network connection.
 *
 * @return The result of the operation.
 *         - OPRT_OK: The WiFi network connection was closed successfully.
 *         - Other error codes may be returned in case of failure.
 */
OPERATE_RET netconn_wifi_close(void)
{
    return OPRT_OK;
}

/**
 * @brief Sets the configuration for the Wi-Fi network connection.
 *
 * This function is used to set the configuration for the Wi-Fi network
 * connection.
 *
 * @param cmd The type of configuration to set. This can be one of the values
 * from the `netmgr_conn_config_type_e` enumeration.
 * @param param A pointer to the configuration parameter. The type of the
 * parameter depends on the value of `cmd`.
 *
 * @return The result of the operation. This can be one of the values from the
 * `OPERATE_RET` enumeration.
 */
OPERATE_RET netconn_wifi_set(netmgr_conn_config_type_e cmd, void *param)
{
    netmgr_conn_wifi_t *netmgr_wifi = &s_netmgr_wifi;
    tuya_iot_client_t  *client      = tuya_iot_client_get();
    OPERATE_RET         rt          = OPRT_OK;

    switch (cmd) {
    case NETCONN_CMD_PRI: // set pri will cause status change to reneg the
                          // active connection
        netmgr_wifi->base.pri = *(int *)param;
        netmgr_wifi->base.event_cb(NETCONN_WIFI, netmgr_wifi->base.status);
        break;
    case NETCONN_CMD_IP:
        TUYA_CALL_ERR_RETURN(tal_wifi_set_ip(WF_STATION, (NW_IP_S *)param));
        break;
    case NETCONN_CMD_MAC: // set mac to the station
        TUYA_CALL_ERR_RETURN(tal_wifi_set_mac(WF_STATION, (NW_MAC_S *)param));
        break;
    case NETCONN_CMD_SSID_PSWD: // set ssid&paswd will cause wifi
                                // disconnect&connect
        memcpy(&netmgr_wifi->conn.wifi_conn_info, (netconn_wifi_info_t *)param, sizeof(netconn_wifi_info_t));
        __netconn_wifi_connect();
        break;
    case NETCONN_CMD_COUNTRYCODE:
        memcpy(netmgr_wifi->ccode, (char *)param, strlen((char *)param));
        TUYA_CALL_ERR_RETURN(tal_wifi_set_country_code(netmgr_wifi->ccode));
        break;
    case NETCONN_CMD_NETCFG: {
        netcfg_args_t *netcfg    = (netcfg_args_t *)param;
        netmgr_wifi->netcfg.type = netcfg->type;
        if (netmgr_wifi->netcfg.type & NETCFG_TUYA_BLE || netmgr_wifi->netcfg.type & NETCFG_TUYA_WIFI_AP) {
            tuya_iot_token_get_port_register(client, __netconn_activate_token_get);
        }
    } break;
    case NETCONN_CMD_CLOSE:
        __netconn_wifi_disconnect();
        break;

    case NETCONN_CMD_RESET:
        tal_kv_del("netinfo");
        netmgr_wifi->conn.stat = NETCONN_WIFI_CONN_STOP;
        memset(&netmgr_wifi->conn.wifi_conn_info, 0, sizeof(netmgr_wifi->conn.wifi_conn_info));
        tal_wifi_station_disconnect();
        break;

    case NETCONN_CMD_RECONN_TABLE: {
        /* Override the reconnect back-off table (seconds). A longer table keeps
         * the radio off for longer while the network is down - used by ULP. */
        netmgr_reconn_table_t *rc = (netmgr_reconn_table_t *)param;
        if (NULL == rc || NULL == rc->table || 0 == rc->size) {
            return OPRT_INVALID_PARM;
        }
        uint32_t n = (rc->size > NETCONN_WIFI_CONN_TABLE) ? NETCONN_WIFI_CONN_TABLE : rc->size;
        memcpy(netmgr_wifi->conn.table, rc->table, n * sizeof(uint32_t));
        netmgr_wifi->conn.table_size = n;
        netmgr_wifi->conn.count      = 0;
        PR_NOTICE("reconn table set, %d entries (last %ds)", n, netmgr_wifi->conn.table[n - 1]);
    } break;

    default:
        return OPRT_NOT_SUPPORTED;
    }

    return OPRT_OK;
}

/**
 * @brief Retrieves the network connection configuration for WiFi.
 *
 * This function is used to get the network connection configuration for WiFi.
 *
 * @param cmd The type of network connection configuration to retrieve.
 * @param param A pointer to the parameter structure for the network connection
 * configuration.
 *
 * @return The result of the operation.
 */
OPERATE_RET netconn_wifi_get(netmgr_conn_config_type_e cmd, void *param)
{
    netmgr_conn_wifi_t *netmgr_wifi = &s_netmgr_wifi;
    OPERATE_RET         rt          = OPRT_OK;

    switch (cmd) {
    case NETCONN_CMD_PRI: // set pri will cause status change to reneg the
                          // active connection
        netmgr_wifi->base.pri = *(int *)param;
        netmgr_wifi->base.event_cb(NETCONN_WIFI, netmgr_wifi->base.status);
        break;
    case NETCONN_CMD_MAC: // set mac to the station
        TUYA_CALL_ERR_RETURN(tal_wifi_get_mac(WF_STATION, (NW_MAC_S *)param));
        break;
    case NETCONN_CMD_SSID_PSWD: // set ssid&paswd will cause wifi
                                // disconnect&connect
        memcpy((netconn_wifi_info_t *)param, &netmgr_wifi->conn.wifi_conn_info, sizeof(netconn_wifi_info_t));
        break;
    case NETCONN_CMD_COUNTRYCODE:
        memcpy((char *)param, netmgr_wifi->ccode, strlen(netmgr_wifi->ccode));
        break;
    case NETCONN_CMD_IP:
        TUYA_CALL_ERR_RETURN(tal_wifi_get_ip(WF_STATION, (NW_IP_S *)param));
        break;
    case NETCONN_CMD_NETCFG: {
        netcfg_args_t *netcfg = (netcfg_args_t *)param;
        memcpy(netcfg, &netmgr_wifi->netcfg, sizeof(netcfg_args_t));
    } break;
    case NETCONN_CMD_STATUS:
        *(netmgr_status_e *)param = netmgr_wifi->base.status;
        break;
    case NETCONN_CMD_RSSI:
        TUYA_CALL_ERR_RETURN(tal_wifi_station_get_conn_ap_rssi((int8_t *)param));
        break;
    default:
        return OPRT_NOT_SUPPORTED;
    }

    return OPRT_OK;
}
