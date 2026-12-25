/* Build with the production estimator. Optional stdin rows: label active mv ticks. */
#include "../private/tdd_power_estimator.h"
#include <assert.h>
#include <stdio.h>

static void feed(db_battery_t *b, bool active, unsigned mv, unsigned ticks)
{
    while (ticks--) db_battery_sample(b, true, active, mv, 4300);
}

static void test_battery_cold_start(void)
{
    db_battery_t b = {0};
    feed(&b, false, 4068, 100);
    feed(&b, false, 3950, 20);
    assert(b.source == TDL_POWER_SUPPLY_UNKNOWN);
    feed(&b, false, 3896, 19);
    feed(&b, false, 0, 1);
    feed(&b, false, 3896, 19);
    db_battery_sample(&b, false, false, 3896, 4300);
    feed(&b, false, 3896, 19);
    assert(b.source == TDL_POWER_SUPPLY_UNKNOWN);
    feed(&b, false, 3896, 1);
    assert(b.source == TDL_POWER_SUPPLY_BATTERY_LIKELY);
    feed(&b, false, 3490, 8);
    assert(b.band == TDL_BATTERY_LEVEL_LOW);

    b = (db_battery_t){0};
    feed(&b, false, 3450, 20);
    assert(b.source == TDL_POWER_SUPPLY_BATTERY_LIKELY && b.band == TDL_BATTERY_LEVEL_LOW);
    feed(&b, true, 3740, 3);
    assert(b.source == TDL_POWER_SUPPLY_CHARGING);
    feed(&b, false, 3700, 21);
    assert(b.source == TDL_POWER_SUPPLY_UNKNOWN && b.checking_stop);
    feed(&b, false, 3700, 61);
    assert(b.source == TDL_POWER_SUPPLY_BATTERY_LIKELY);
}

static void test_stop_and_unplug(void)
{
    db_battery_t b = {0};
    feed(&b, false, 3450, 8);
    assert(b.band == TDL_BATTERY_LEVEL_LOW);
    feed(&b, true, 4013, 2);
    assert(b.source != TDL_POWER_SUPPLY_CHARGING);
    db_battery_sample(&b, false, false, 4013, 4300);
    feed(&b, true, 4013, 2);
    assert(b.source != TDL_POWER_SUPPLY_CHARGING);
    feed(&b, true, 4013, 60);
    assert(b.source == TDL_POWER_SUPPLY_CHARGING);
    feed(&b, false, 4068, 3);
    assert(b.source == TDL_POWER_SUPPLY_UNKNOWN && b.band == TDL_BATTERY_LEVEL_HIGH);
    feed(&b, false, 4068, 29);
    feed(&b, false, 0, 1);
    feed(&b, false, 4068, 31);
    assert(b.source == TDL_POWER_SUPPLY_UNKNOWN);
    feed(&b, false, 4068, 1);
    assert(b.source == TDL_POWER_SUPPLY_EXTERNAL_LIKELY);
    feed(&b, false, 3896, 16);
    feed(&b, false, 4068, 4);
    assert(b.source == TDL_POWER_SUPPLY_EXTERNAL_LIKELY);
    feed(&b, false, 3896, 20);
    assert(b.source == TDL_POWER_SUPPLY_BATTERY_LIKELY && b.band == TDL_BATTERY_LEVEL_HIGH);
    feed(&b, false, 3803, 64);
    assert(b.band == TDL_BATTERY_LEVEL_HIGH);
    feed(&b, false, 4068, 40);
    assert(b.source == TDL_POWER_SUPPLY_EXTERNAL_LIKELY);
    feed(&b, true, 3820, 3);
    assert(b.source == TDL_POWER_SUPPLY_CHARGING);
}

static void test_partial_and_low(void)
{
    db_battery_t b = {0};
    feed(&b, false, 3900, 1);
    feed(&b, true, 3824, 80);
    feed(&b, false, 3690, 120);
    assert(b.source == TDL_POWER_SUPPLY_BATTERY_LIKELY && b.band == TDL_BATTERY_LEVEL_HIGH);
    feed(&b, false, 3690, 41);
    assert(b.band == TDL_BATTERY_LEVEL_NORMAL);
    feed(&b, false, 3560, 40);
    assert(b.band == TDL_BATTERY_LEVEL_LIMITED);
    feed(&b, false, 3620, 60);
    assert(b.band == TDL_BATTERY_LEVEL_LIMITED);
    feed(&b, false, 3490, 7);
    assert(b.band == TDL_BATTERY_LEVEL_LIMITED);
    feed(&b, false, 3600, 1);
    feed(&b, false, 3490, 8);
    assert(b.band == TDL_BATTERY_LEVEL_LOW);
    feed(&b, true, 4010, 40);
    feed(&b, false, 4060, 52);
    assert(b.source == TDL_POWER_SUPPLY_EXTERNAL_LIKELY);
    feed(&b, false, 3390, 8);
    assert(b.source != TDL_POWER_SUPPLY_EXTERNAL_LIKELY && b.band == TDL_BATTERY_LEVEL_LOW);
}

static void test_ambiguous(void)
{
    db_battery_t b = {0};
    feed(&b, false, 4068, 200);
    assert(b.source == TDL_POWER_SUPPLY_UNKNOWN);
    feed(&b, true, 4110, 60);
    feed(&b, false, 4000, 120);
    assert(b.source == TDL_POWER_SUPPLY_UNKNOWN);
    feed(&b, false, 4400, 32);
    assert(b.source == TDL_POWER_SUPPLY_EXTERNAL_LIKELY);
    feed(&b, false, 3896, 24);
    assert(b.source == TDL_POWER_SUPPLY_BATTERY_LIKELY);
    feed(&b, false, 4040, 8);
    assert(b.source == TDL_POWER_SUPPLY_BATTERY_LIKELY);
}

int main(int argc, char **argv)
{
    (void)argv;
    test_battery_cold_start();
    test_stop_and_unplug();
    test_partial_and_low();
    test_ambiguous();
    if (argc == 1) return 0;

    db_battery_t b = {0};
    char label[48];
    unsigned active, mv, ticks;
    const char *sources[] = {"unknown", "charging", "usb-likely", "battery-likely"};
    const char *bands[] = {"-", "low", "quarter", "half", "full"};
    while (scanf("%47s %u %u %u", label, &active, &mv, &ticks) == 4) {
        db_battery_t last = b;
        feed(&b, active, mv, ticks);
        if (last.source != b.source || last.band != b.band) {
            printf("%s %u %s %s\n", label, mv, sources[b.source], bands[b.band]);
        }
    }
    return 0;
}
