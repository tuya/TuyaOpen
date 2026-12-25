/**
 * @file tdl_power_types.h
 * @brief Shared power contract types (chip-agnostic), used by both manage & driver layers.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __TDL_POWER_TYPES_H__
#define __TDL_POWER_TYPES_H__

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Handle to the (single) power device on a board. */
typedef void *TDL_POWER_HANDLE;

/**
 * @brief Power-domain semantic roles (bitfield, OR-able into a mask).
 * Roles are cross-board; boards map physical pin/channel to a role at registration.
 * uint32_t caps at 32 domains; append at the tail, no board-private range.
 */
typedef enum {
    TDL_PWR_DOMAIN_DISPLAY     = 1u << 0, // display (EINK_3V3 / EPD_3V3)
    TDL_PWR_DOMAIN_SD          = 1u << 1, // SD card
    TDL_PWR_DOMAIN_AUDIO       = 1u << 2, // audio / speaker (PA)
    TDL_PWR_DOMAIN_CAMERA      = 1u << 3, // camera main
    TDL_PWR_DOMAIN_CAMERA_AVDD = 1u << 4,
    TDL_PWR_DOMAIN_CAMERA_DVDD = 1u << 5,
    TDL_PWR_DOMAIN_RTC         = 1u << 6,
    TDL_PWR_DOMAIN_JOYSTICK    = 1u << 7,
    TDL_PWR_DOMAIN_CELLULAR    = 1u << 8, // 4G/cellular module supply
    TDL_PWR_DOMAIN_MAIN        = 1u << 9, // board main power latch / hold
} TDL_POWER_DOMAIN_E;

/** Charge state (3-state contract; 2-state boards never report FULL). */
typedef enum {
    TDL_CHG_DISCHARGE = 0,
    TDL_CHG_CHARGING,
    TDL_CHG_FULL,
} TDL_CHG_STATE_E;

/** The two LIKELY states are estimates, never proof of cable presence or full charge. */
typedef enum {
    TDL_POWER_SUPPLY_UNKNOWN = 0,
    TDL_POWER_SUPPLY_CHARGING,
    TDL_POWER_SUPPLY_EXTERNAL_LIKELY,
    TDL_POWER_SUPPLY_BATTERY_LIKELY,
} TDL_POWER_SUPPLY_STATE_E;

/** Coarse under-load estimate. HIGH does not imply a measured 100% SOC. */
typedef enum {
    TDL_BATTERY_LEVEL_UNKNOWN = 0,
    TDL_BATTERY_LEVEL_LOW,
    TDL_BATTERY_LEVEL_LIMITED,
    TDL_BATTERY_LEVEL_NORMAL,
    TDL_BATTERY_LEVEL_HIGH,
} TDL_BATTERY_LEVEL_E;

#if defined(ENABLE_POWER_ADC_DIAGNOSTICS) && ENABLE_POWER_ADC_DIAGNOSTICS
/** Optional measurements captured before filtering in the same sample window. */
typedef struct {
    uint32_t raw[4];       // first valid ADC codes, in acquisition order
    uint32_t input_mv;     // ADC input, before applying the voltage divider ratio
    uint32_t reference_mv; // reference used for conversion
    uint32_t instant_mv;   // sensed rail after divider compensation, before filtering
    uint8_t raw_count;     // populated entries in raw[], zero if unavailable
} TDL_POWER_ADC_DIAGNOSTICS_T;
#endif

/** A coherent sample. Raw measurements remain separate from display estimates. */
typedef struct {
    uint32_t                 sample_id;      // changes on each acquisition, not each read
    uint32_t                 voltage_mv;     // backend voltage, zero if unavailable
    BOOL_T                   charger_valid;
    BOOL_T                   charger_active; // instantaneous, valid only when charger_valid
    TDL_POWER_SUPPLY_STATE_E supply;         // debounced or inferred
    TDL_BATTERY_LEVEL_E      level;          // last valid battery band
#if defined(ENABLE_POWER_ADC_DIAGNOSTICS) && ENABLE_POWER_ADC_DIAGNOSTICS
    TDL_POWER_ADC_DIAGNOSTICS_T adc;
#endif
} TDL_POWER_BATTERY_STATUS_T;

/** Charge state-change callback. */
typedef void (*TDL_CHG_EVENT_CB)(TDL_CHG_STATE_E state, void *arg);

/** One point on a battery discharge (OCV->SOC) curve. */
typedef struct {
    uint16_t mv;  // pack terminal voltage
    uint8_t  pct; // 0..100
} TDL_POWER_OCV_PT_T;

/** Board-declared battery landmarks (facts/recommendations, not policy). */
typedef struct {
    uint16_t                  v_full_mv;     // full (100%)
    uint16_t                  v_empty_mv;    // empty (0%); v_full/v_empty also = linear endpoints
    uint16_t                  v_low_mv;      // recommended low-battery threshold (0 = unspecified)
    uint16_t                  v_critical_mv; // recommended shutdown threshold (0 = unspecified)
    const TDL_POWER_OCV_PT_T *curve;         // optional mV->% table (ascending mv); NULL = linear
    uint8_t                   curve_cnt;
} TDL_POWER_BATTERY_INFO_T;

/** Device-level static facts, passed at register and read via tdl_power_get_info(). */
typedef struct {
    TDL_POWER_BATTERY_INFO_T battery;
} TDL_POWER_INFO_T;

#ifdef __cplusplus
}
#endif

#endif /* __TDL_POWER_TYPES_H__ */
