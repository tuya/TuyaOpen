/* Display estimates only. PE4 reports charger activity, not cable presence. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tdl_power_types.h"

typedef struct {
    TDL_POWER_SUPPLY_STATE_E source;
    TDL_BATTERY_LEVEL_E band;
    bool checking_stop;
    uint8_t stat_changes;
    uint8_t battery_ticks;
    uint32_t charge_mv;
    uint32_t usb_mv;
    uint32_t battery_mv;
    uint32_t stop_ticks;
    uint32_t source_ticks;
    uint32_t hold_ticks;
    uint32_t band_ticks;
    TDL_BATTERY_LEVEL_E pending;
} db_battery_t;

enum {
    DB_SAMPLE_MS = 250,
    SECOND = 1000 / DB_SAMPLE_MS,
    STOP_CONFIRM = 8 * SECOND,
    STOP_WINDOW = 20 * SECOND,
    DROP_CONFIRM = 5 * SECOND,
    SETTLE = 30 * SECOND,
    BAND_CONFIRM = 10 * SECOND,
    LOW_CONFIRM = 2 * SECOND,
    BATTERY_BELOW_MV = 3950,
    STOP_MIN_MV = 3980,
    STOP_SAG_MV = 60,
    UNPLUG_DROP_MV = 120,
};

/* Empirical bands for the switched rail under load, not cell SOC thresholds. */
static TDL_BATTERY_LEVEL_E voltage_band(const db_battery_t *b, uint32_t mv)
{
    if (mv >= (b->band == TDL_BATTERY_LEVEL_HIGH ? 3750U : 3790U)) return TDL_BATTERY_LEVEL_HIGH;
    if (mv >= (b->band >= TDL_BATTERY_LEVEL_NORMAL ? 3600U : 3640U)) return TDL_BATTERY_LEVEL_NORMAL;
    if (mv > (b->band >= TDL_BATTERY_LEVEL_LIMITED ? 3500U : 3540U)) return TDL_BATTERY_LEVEL_LIMITED;
    return TDL_BATTERY_LEVEL_LOW;
}

static void update_band(db_battery_t *b, uint32_t mv)
{
    TDL_BATTERY_LEVEL_E target = voltage_band(b, mv);
    /* A long charging session can start with a red icon. Do not restore that
     * stale band for ten seconds when the first post-charge reading is high. */
    if (b->band == TDL_BATTERY_LEVEL_UNKNOWN || (b->checking_stop && b->stop_ticks == 1U && target > b->band)) {
        b->band = target;
        return;
    }
    if (b->hold_ticks) --b->hold_ticks;
    if (target == b->band || (b->hold_ticks && target < b->band && target != TDL_BATTERY_LEVEL_LOW)) {
        b->band_ticks = 0;
        return;
    }
    if (target != b->pending) {
        b->pending = target;
        b->band_ticks = 0;
    }
    if (++b->band_ticks >= (target == TDL_BATTERY_LEVEL_LOW ? LOW_CONFIRM : BAND_CONFIRM)) {
        b->band_ticks = 0;
        /* Allow low warning immediately after confirmation, even while settling. */
        if (target == TDL_BATTERY_LEVEL_LOW || target > b->band) b->band = target;
        else --b->band;
    }
}

static void update_source(db_battery_t *b, uint32_t mv, uint32_t external_mv)
{
    /* Without a prior charging edge, a cold boot can otherwise stay UNKNOWN
     * for an entire discharge. Keep the stop observation window independent. */
    if (b->source == TDL_POWER_SUPPLY_UNKNOWN && !b->checking_stop && mv < BATTERY_BELOW_MV) {
        b->source_ticks = 0;
        if (++b->battery_ticks >= DROP_CONFIRM) {
            b->source = TDL_POWER_SUPPLY_BATTERY_LIKELY;
            b->battery_mv = mv;
            b->battery_ticks = 0;
        }
        return;
    }
    b->battery_ticks = 0;
    if (b->source == TDL_POWER_SUPPLY_EXTERNAL_LIKELY) {
        /* A full charger can leave PE4 high across unplug. Compare with the
         * original stable plateau rather than following the falling rail. */
        if (mv >= external_mv || (mv >= BATTERY_BELOW_MV && mv + UNPLUG_DROP_MV > b->usb_mv)) {
            b->source_ticks = 0;
        } else if (++b->source_ticks >= DROP_CONFIRM || mv <= 3500U) {
            b->source = TDL_POWER_SUPPLY_BATTERY_LIKELY;
            b->hold_ticks = SETTLE;
            b->source_ticks = 0;
        }
        return;
    }

    /* Require recent charging plus a high, non-falling rail for a normal
     * charge termination. Above the cell range a cold start is also plausible. */
    bool plateau = b->checking_stop && b->charge_mv && mv >= STOP_MIN_MV &&
                   mv + STOP_SAG_MV >= b->charge_mv;
    /* Reconnecting a recently full device need not toggle STAT. Only use a
     * rising step if a preceding disconnect was already observed. */
    bool rising = b->source == TDL_POWER_SUPPLY_BATTERY_LIKELY && b->battery_mv &&
                  mv >= 4000U && mv >= b->battery_mv + 150U;
    if (mv >= external_mv || plateau || rising) {
        if (++b->source_ticks >= STOP_CONFIRM) {
            b->source = TDL_POWER_SUPPLY_EXTERNAL_LIKELY;
            b->usb_mv = mv;
            b->battery_mv = 0;
            b->checking_stop = false;
            b->source_ticks = 0;
        }
    } else {
        b->source_ticks = 0;
    }
    if (b->source == TDL_POWER_SUPPLY_BATTERY_LIKELY && !b->source_ticks) {
        b->battery_mv = b->battery_mv ? (31U * b->battery_mv + mv + 16U) / 32U : mv;
    }
    if (b->checking_stop && ++b->stop_ticks >= STOP_WINDOW) {
        b->checking_stop = false;
        b->source = mv < STOP_MIN_MV ? TDL_POWER_SUPPLY_BATTERY_LIKELY : TDL_POWER_SUPPLY_UNKNOWN;
        b->source_ticks = 0;
    }
}

static void db_battery_sample(db_battery_t *b, bool stat_valid, bool active, uint32_t mv, uint32_t external_mv)
{
    if (!stat_valid || active != (b->source == TDL_POWER_SUPPLY_CHARGING)) {
        b->source_ticks = 0;
        b->battery_ticks = 0;
        b->band_ticks = 0;
        if (!stat_valid) {
            b->stat_changes = 0;
            return;
        }
        if (++b->stat_changes < 3U) return;
        b->source = active ? TDL_POWER_SUPPLY_CHARGING : TDL_POWER_SUPPLY_UNKNOWN;
        b->checking_stop = !active;
        b->stop_ticks = 0;
        b->hold_ticks = active ? 0 : SETTLE;
        if (active) {
            b->charge_mv = 0;
            b->battery_mv = 0;
        }
    }
    b->stat_changes = 0;
    if (!mv) {
        b->source_ticks = 0;
        b->battery_ticks = 0;
        b->band_ticks = 0;
        return;
    }
    if (b->source == TDL_POWER_SUPPLY_CHARGING) {
        /* Keep the last battery band hidden under the charging icon. */
        b->charge_mv = b->charge_mv ? (15U * b->charge_mv + mv + 8U) / 16U : mv;
        return;
    }

    update_source(b, mv, external_mv);
    if (b->source == TDL_POWER_SUPPLY_EXTERNAL_LIKELY) {
        b->band_ticks = 0;
        return;
    }
    update_band(b, mv);
}
