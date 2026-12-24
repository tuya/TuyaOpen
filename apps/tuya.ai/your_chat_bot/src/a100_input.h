#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    bool held, down, raw;
    uint32_t edge, pressed;
} key_t100;

// A press begun during setup must be released before either key is armed.
static inline bool keys_armed(bool enabled, bool power, bool talk, bool *armed)
{
    if (!enabled) *armed = false;
    else if (!power && !talk) *armed = true;
    return *armed;
}

enum { NO_KEY, SHORT_KEY, LONG_KEY };

static inline int key_step(key_t100 *key, bool raw, uint32_t now, uint32_t threshold)
{
    if (raw != key->raw) {
        key->raw = raw;
        key->edge = now;
    }
    if (raw != key->down && now - key->edge >= 40) {
        key->down = raw;
        if (!raw) {
            if (key->held) return NO_KEY;
            return key->edge - key->pressed >= threshold ? LONG_KEY : SHORT_KEY;
        }
        key->pressed = key->edge;
        key->held = false;
    }
    if (raw && key->down && !key->held && now - key->pressed >= threshold) {
        key->held = true;
        return LONG_KEY;
    }
    return NO_KEY;
}

typedef struct {
    int baseline;
    unsigned crossings;
    uint32_t last;
} shake_t100;

static inline bool shake_step(shake_t100 *s, int mag, uint32_t now)
{
    if (!s->baseline) s->baseline = mag;
    int delta = mag - s->baseline;
    if (now - s->last > 400) s->crossings = 0;
    if (!s->crossings) s->baseline += delta / 32;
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

static inline bool shake_expired(uint32_t now, uint32_t started)
{
    return now - started >= 3000u;
}

// Start a fresh silence interval when the conversation becomes idle again.
typedef struct {
    bool waiting;
    uint32_t since;
} chat_idle_timer_t;

static inline bool chat_idle_expired(chat_idle_timer_t *timer, bool waiting, uint32_t now)
{
    if (!timer->waiting || !waiting) timer->since = now;
    timer->waiting = waiting;
    return waiting && now - timer->since >= 30000u;
}
