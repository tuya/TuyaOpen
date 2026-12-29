/**
 * @file a100_input.h
 * @brief A100 a100 input.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    bool     held, down, raw;
    uint32_t edge, pressed;
} key_t100;

// A press begun during setup must be released before either key is armed.
static inline bool keys_armed(bool enabled, bool power, bool talk, bool *armed)
{
    if (!enabled)
        *armed = false;
    else if (!power && !talk)
        *armed = true;
    return *armed;
}

enum { NO_KEY, SHORT_KEY, LONG_KEY };

static inline int key_step(key_t100 *key, bool raw, uint32_t now, uint32_t threshold)
{
    if (raw != key->raw) {
        key->raw  = raw;
        key->edge = now;
    }
    if (raw != key->down && now - key->edge >= 40) {
        key->down = raw;
        if (!raw) {
            if (key->held)
                return NO_KEY;
            return key->edge - key->pressed >= threshold ? LONG_KEY : SHORT_KEY;
        }
        key->pressed = key->edge;
        key->held    = false;
    }
    if (raw && key->down && !key->held && now - key->pressed >= threshold) {
        key->held = true;
        return LONG_KEY;
    }
    return NO_KEY;
}

typedef struct {
    int      baseline;
    unsigned crossings;
    uint32_t last;
} shake_t100;

static inline bool shake_step(shake_t100 *s, int mag, uint32_t now)
{
    if (!s->baseline)
        s->baseline = mag;
    int delta = mag - s->baseline;
    if (now - s->last > 400)
        s->crossings = 0;
    if (!s->crossings)
        s->baseline += delta / 32;
    // High-low-high-low-high completes two round trips.
    if ((s->crossings & 1) ? delta < -16384 : delta > 16384) {
        s->last = now;
        if (++s->crossings == 5) {
            s->crossings = 0;
            return true;
        }
    }
    return false;
}

enum { MOTION_IDLE, MOTION_PROBE_FAILED, MOTION_LOST, MOTION_ONLINE, MOTION_SHAKE };

typedef struct {
    shake_t100 gesture;
    uint32_t   failed_at;
    unsigned   errors;
    bool       ready, retry;
} motion_t100;

static inline int motion_poll(motion_t100 *m, bool enabled, uint32_t now, bool (*init)(void),
                              bool (*read_axes)(int16_t[3]))
{
    if (!enabled) {
        m->gesture = (shake_t100){0};
        return MOTION_IDLE;
    }
    if (!m->ready) {
        if (m->retry && now - m->failed_at < 2000u)
            return MOTION_IDLE;
        if (!init()) {
            m->failed_at = now;
            m->retry     = true;
            return MOTION_PROBE_FAILED;
        }
        // Wait one polling period for the first conversion.
        m->ready = true;
        m->retry = false;
        return MOTION_IDLE;
    }

    int16_t axes[3];
    if (!read_axes(axes)) {
        // Never join two partial gestures across a missing sample.
        m->gesture = (shake_t100){0};
        if (++m->errors < 5)
            return MOTION_IDLE;
        *m = (motion_t100){.failed_at = now, .retry = true};
        return MOTION_LOST;
    }
    m->errors  = 0;
    int  mag   = axes[0] * axes[0] + axes[1] * axes[1] + axes[2] * axes[2];
    bool first = !m->gesture.baseline;
    if (shake_step(&m->gesture, mag, now))
        return MOTION_SHAKE;
    return first && mag ? MOTION_ONLINE : MOTION_IDLE;
}

static inline bool shake_expired(uint32_t now, uint32_t started)
{
    return now - started >= 3000u;
}

// Start a fresh silence interval when the conversation becomes idle again.
typedef struct {
    bool     waiting;
    uint32_t since;
} chat_idle_timer_t;

static inline bool chat_idle_expired(chat_idle_timer_t *timer, bool waiting, uint32_t now)
{
    if (!timer->waiting || !waiting)
        timer->since = now;
    timer->waiting = waiting;
    return waiting && now - timer->since >= 30000u;
}
