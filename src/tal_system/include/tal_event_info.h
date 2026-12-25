/**
 * @file tal_event_info.h
 * @brief Event information definitions for Tuya Open Link Up Switch system.
 *
 * This header file defines various event macros used for device health,
 * network status, and system operations within the Tuya Open Link Up Switch project.
 *
 * @copyright Copyright (c) 2021-2025 Tuya Inc. All Rights Reserved.
 *
 * 2025-07-11   yangjie     add EVENT_LINK_TYPE_CHG
 *
 */

#ifndef __TAL_EVENT_INFO_H__
#define __TAL_EVENT_INFO_H__

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/***********************************************************
************************macro define************************
***********************************************************/
/*
event name max length is 16, EVENT_NAME_MAX_LEN is defined in tal_event.h
*/

#define EVENT_REBOOT_REQ                                                                                               \
    "dev.reboot.req" // device health check reboot request, application should subscribe it if needed
#define EVENT_REBOOT_ACK "dev.reboot.ack" // device health check reboot ack, application should publish when it ready
#define EVENT_LAN_CLIENT_CLOSE  "lan.cli.close" // lan client close
#define EVENT_RSC_UPDATE        "rsc.update"    // register center changed
#define EVENT_HEALTH_ALERT      "health.alert"  // health alert
#define EVENT_LINK_STATUS_CHG   "link.status"   // link status change
#define EVENT_LINK_TYPE_CHG     "link.type"     // link conn change
#define EVENT_RESET             "dev.reset"     // device reset
#define EVENT_MQTT_CONNECTED    "mqtt.con"      // mqtt connect
#define EVENT_MQTT_DISCONNECTED "mqtt.disc"     // mqtt disconnect
#define EVENT_TIME_SYNC         "time.sync"     // time sync
#define EVENT_LINK_ACTIVATE     "link.activate" // linkage got activate info

/* Provisioning milestones. No credentials are included in these notifications. */
#define EVENT_BLE_PAIR_BEGIN    "ble.pair.begin" // unbound peer paired
#define EVENT_BLE_PAIR_END      "ble.pair.end"   // unbound peer disconnected
#define EVENT_WIFI_JOIN_FAILED  "wifi.join.fail" // station association or DHCP failed
#define EVENT_ACTIVATE_FAILED   "activate.fail"  // activation attempt failed, SDK may retry

#define EVENT_DEVICE_META_REPORT  "dev.meta.rpt" // device meta report success
#define EVENT_AI_CLIENT_RUN   "ai.client.run"   // ai client run
#define EVENT_AI_CLIENT_CLOSE "ai.client.close" // ai client close

#define EVENT_OTA_START_NOTIFY    "ota.start"
#define EVENT_OTA_PROCESS_NOTIFY  "ota.process"
#define EVENT_OTA_FAILED_NOTIFY   "ota.failed"
#define EVENT_OTA_FINISHED_NOTIFY "ota.finished"

/***********************************************************
***********************typedef define***********************
***********************************************************/

/***********************************************************
********************function declaration********************
***********************************************************/

#ifdef __cplusplus
}
#endif

#endif /* __TAL_EVENT_INFO_H__ */
