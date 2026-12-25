#include "tal_api.h"
#include "desk_buddy_motion.h"

#if defined(ENABLE_MOTION_SC7A20)
#include "tdl_motion_manage.h"
#include <stdatomic.h>

typedef enum {
    MOTION_NONE,
    MOTION_SHAKE,
    MOTION_LEFT,
    MOTION_RIGHT,
    MOTION_ACCELERATE,
    MOTION_PICKUP,
} MOTION_STATE;

enum {
    EVENT_HOLD_MS = 1500,
    SHAKE_WINDOW_MS = 450,
    IRQ_TIMEOUT_MS = 3000,
    READ_RETRY_MS = 100,
    SAMPLE_RATE_HZ = 25,
    OPEN_RETRY_MS = 5000,
};

static atomic_int motion_state;
static TDL_MOTION_HANDLE sensor;
static TDL_MOTION_HANDLE pending_close;
static bool open_attempted;

void desk_buddy_motion_suspend(void)
{
    if (sensor != NULL && tdl_motion_close(sensor) != OPRT_OK) {
        pending_close = sensor;
        PR_WARN("[MOTION] Close failed, retry before reopening");
    }
    sensor = NULL;
    open_attempted = false;
    atomic_store(&motion_state, MOTION_NONE);
}

static void motion_data_ready(TDL_MOTION_HANDLE sensor, TDL_MOTION_EVENT_E event, void *arg)
{
    (void)sensor;
    if (event == TDL_MOTION_EVENT_DATA_READY) {
        (void)tal_semaphore_post(arg);
    }
}

void desk_buddy_motion_process(uint32_t now_ms, bool data_ready, SEM_HANDLE ready_event)
{
    static uint32_t last_sample_ms, last_open_ms, event_ms, last_swing_ms;
    static bool have_gravity, retry_sample;
    static uint32_t failed_at;
    static unsigned swings, lift_samples, acceleration_samples;
    static float gravity[3], last_swing[3];
    static bool was_flat;
    static int last_tilt;

    if (now_ms - event_ms >= EVENT_HOLD_MS) atomic_store(&motion_state, MOTION_NONE);

    if (sensor == NULL) {
        if (open_attempted && now_ms - last_open_ms < OPEN_RETRY_MS) return;
        open_attempted = true;
        last_open_ms = now_ms;
        if (pending_close != NULL) {
            if (tdl_motion_close(pending_close) != OPRT_OK) return;
            pending_close = NULL;
        }
        TDL_MOTION_HANDLE device = tdl_motion_find_dev(MOTION_NAME);
        TDL_MOTION_OPEN_CFG_T cfg = {
            .sample_cfg = {.accel_range = TDL_MOTION_ACCEL_RANGE_2G, .sample_rate_hz = SAMPLE_RATE_HZ},
            .events_enabled = true,
        };
        /* Clear a notification left by the previous session before arming INT1. */
        (void)tal_semaphore_wait(ready_event, 0U);
        if (device == NULL || tdl_motion_set_callback(device, motion_data_ready, ready_event) != OPRT_OK ||
            tdl_motion_open(&device, &cfg) != OPRT_OK) {
            PR_WARN("[MOTION] SC7A20 unavailable");
            return;
        }
        sensor = device;
        have_gravity = false;
        retry_sample = false;
        swings = 0U;
        lift_samples = 0U;
        acceleration_samples = 0U;
        last_sample_ms = (uint32_t)tal_system_get_millisecond();
        PR_NOTICE("[MOTION] SC7A20 %u Hz, INT1 rising-edge data ready", (unsigned)SAMPLE_RATE_HZ);
        return;
    }

    if (now_ms - last_sample_ms >= IRQ_TIMEOUT_MS) {
        PR_WARN("[MOTION] SC7A20 data-ready recovery timeout");
        desk_buddy_motion_suspend();
        open_attempted = true;
        last_open_ms = now_ms;
        return;
    }

    if (retry_sample ? now_ms - failed_at < READ_RETRY_MS : !data_ready) return;
    TDL_MOTION_DATA_T data;
    OPERATE_RET rt = tdl_motion_read(sensor, &data);
    if (rt != OPRT_OK || !data.accel_valid) {
        if (!retry_sample) PR_WARN("[MOTION] SC7A20 read failed: %d, retrying pending IRQ", rt);
        retry_sample = true;
        failed_at = now_ms;
        return;
    }
    retry_sample = false;
    last_sample_ms = now_ms;

    const float acceleration[] = {data.accel_mps2.x, data.accel_mps2.y, data.accel_mps2.z};
    float dynamic[3];
    float force_squared = 0.0f, swing_alignment = 0.0f, magnitude_squared = 0.0f;
    for (unsigned axis = 0; axis < 3U; ++axis) {
        if (!have_gravity) gravity[axis] = acceleration[axis];
        dynamic[axis] = acceleration[axis] - gravity[axis];
        gravity[axis] += dynamic[axis] * 0.18f;
        force_squared += dynamic[axis] * dynamic[axis];
        swing_alignment += dynamic[axis] * last_swing[axis];
        magnitude_squared += acceleration[axis] * acceleration[axis];
    }

    const bool flat = gravity[2] > 8.5f || gravity[2] < -8.5f;
    const float lift = gravity[2] < 0.0f ? -dynamic[2] : dynamic[2];
    /* The Watch display rotates 90 degrees. Map native Y to screen X. */
    const float sideways = -gravity[1];
    const int tilt = sideways < -3.2f ? -1 : sideways > 3.2f ? 1 : 0;
    if (!have_gravity) {
        have_gravity = true;
        was_flat = flat;
        last_tilt = tilt;
        return;
    }

    if (now_ms - last_swing_ms > SHAKE_WINDOW_MS) swings = 0U;
    MOTION_STATE event = MOTION_NONE;
    if (force_squared >= 12.25f && (swings == 0U || swing_alignment < -8.0f)) {
        for (unsigned axis = 0; axis < 3U; ++axis) last_swing[axis] = dynamic[axis];
        last_swing_ms = now_ms;
        if (++swings >= 3U) {
            event = MOTION_SHAKE;
            swings = 0U;
        }
    }
    /* Report the side tilt first when the same motion also lifts the watch. */
    if (event == MOTION_NONE && tilt != 0 && last_tilt != tilt) {
        event = tilt < 0 ? MOTION_LEFT : MOTION_RIGHT;
    }
    if (tilt != 0 || (sideways > -2.0f && sideways < 2.0f)) last_tilt = tilt;

    /* A flat lift adds acceleration along gravity. A tilted lift changes its direction. */
    lift_samples = was_flat && lift >= 2.8f ? lift_samples + 1U : 0U;
    if (event == MOTION_NONE && was_flat && (lift_samples == 2U ||
        (gravity[2] > -7.0f && gravity[2] < 7.0f))) {
        event = MOTION_PICKUP;
        was_flat = false;
    }
    if (flat && force_squared < 1.0f) was_flat = true;

    /* A tilt can change individual axes while the overall magnitude stays near 1 g. */
    if (force_squared >= 20.25f && (magnitude_squared < 72.25f || magnitude_squared > 121.0f) && swings < 2U) {
        if (acceleration_samples < 2U) ++acceleration_samples;
    } else {
        acceleration_samples = 0U;
    }
    if (event == MOTION_NONE && acceleration_samples == 2U) {
        acceleration_samples = 0U;
        event = MOTION_ACCELERATE;
    }

    MOTION_STATE shown = atomic_load(&motion_state);
    bool side_tilt = event == MOTION_LEFT || event == MOTION_RIGHT;
    if (event != MOTION_NONE && (shown == MOTION_NONE || event == MOTION_SHAKE ||
        (side_tilt && shown != MOTION_SHAKE) ||
        (event == MOTION_ACCELERATE && shown != MOTION_SHAKE && shown != MOTION_ACCELERATE))) {
        shown = event;
        event_ms = now_ms;
    }
    atomic_store(&motion_state, shown);
}

const char *desk_buddy_motion_label(void)
{
    static const char *const labels[] = {
        [MOTION_NONE] = "",
        [MOTION_SHAKE] = "摇晃",
        [MOTION_LEFT] = "左倾",
        [MOTION_RIGHT] = "右倾",
        [MOTION_ACCELERATE] = "加速",
        [MOTION_PICKUP] = "拿起",
    };
    return labels[atomic_load(&motion_state)];
}
#endif
