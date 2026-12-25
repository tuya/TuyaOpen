/* Host simulation of the peripheral task and SC7A20 data-ready interrupts. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define ENABLE_MOTION_SC7A20 1
#define MOTION_NAME "motion"
#define PR_NOTICE(...) ((void)0)
#define PR_WARN(...) ((void)0)
typedef int OPERATE_RET;
typedef int *SEM_HANDLE;
typedef int *TDL_MOTION_HANDLE;
typedef int TDL_MOTION_EVENT_E;
typedef struct {
    struct { int accel_range, sample_rate_hz; } sample_cfg;
    bool events_enabled;
} TDL_MOTION_OPEN_CFG_T;
typedef struct {
    bool accel_valid;
    struct { float x, y, z; } accel_mps2;
} TDL_MOTION_DATA_T;
enum { OPRT_OK, TDL_MOTION_EVENT_DATA_READY, TDL_MOTION_ACCEL_RANGE_2G };

static uint32_t now;
static int mock_device, ready, closes, opens, reads, close_errors;
static TDL_MOTION_DATA_T sample = {.accel_valid = true, .accel_mps2.z = 9.8f};
#define tal_system_get_millisecond() now
#define tal_semaphore_post(arg) (*(int *)(arg) = 1)
#define tal_semaphore_wait(arg, timeout) (*(arg) = 0)
#define tdl_motion_find_dev(name) (&mock_device)

static int tdl_motion_set_callback(TDL_MOTION_HANDLE dev, void (*cb)(TDL_MOTION_HANDLE, int, void *), void *arg)
{
    assert(dev == &mock_device && cb && arg == &ready && !ready);
    return 0;
}

static int tdl_motion_open(TDL_MOTION_HANDLE *dev, TDL_MOTION_OPEN_CFG_T *cfg)
{
    assert(*dev == &mock_device && !mock_device && cfg->events_enabled && cfg->sample_cfg.sample_rate_hz == 25);
    ++opens;
    mock_device = 1;
    return 0;
}

static int tdl_motion_read(TDL_MOTION_HANDLE dev, TDL_MOTION_DATA_T *data)
{
    assert(dev == &mock_device && mock_device);
    ++reads;
    *data = sample;
    return 0;
}

static int tdl_motion_close(TDL_MOTION_HANDLE dev)
{
    assert(dev == &mock_device && mock_device);
    ++closes;
    if (close_errors) {
        --close_errors;
        return -1;
    }
    mock_device = 0;
    return 0;
}

#include "../src/desk_buddy_motion.c"

static void poll(uint32_t elapsed, bool event)
{
    now += elapsed;
    desk_buddy_motion_process(now, event, &ready);
}

int main(void)
{
    poll(0, false);
    poll(40, true);
    sample.accel_mps2.y = -20.0f;
    poll(40, true);
    assert(*desk_buddy_motion_label());
    desk_buddy_motion_suspend();
    desk_buddy_motion_suspend();
    assert(!mock_device && closes == 1 && !*desk_buddy_motion_label());

    ready = 1;
    poll(60000, true);
    assert(mock_device && opens == 2 && reads == 2 && !ready);
    poll(40, true);
    assert(reads == 3 && !*desk_buddy_motion_label());

    close_errors = 2;
    desk_buddy_motion_suspend();
    poll(100, false);
    assert(opens == 2 && closes == 3);
    poll(4999, false);
    assert(opens == 2);
    poll(1, false);
    assert(opens == 3 && closes == 4);
    poll(3000, false);
    assert(!mock_device && closes == 5);
    poll(4999, false);
    assert(!mock_device);
    poll(1, false);
    assert(mock_device && opens == 4);
    return 0;
}
