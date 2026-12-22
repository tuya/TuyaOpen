#include <assert.h>
#include "a100_setup.h"
#include "../../apps/tuya.ai/your_chat_bot/src/a100_input.h"

static void check_key(uint32_t threshold)
{
    key_t100 k = {.held = true, .raw = true, .down = true};
    assert(!key_step(&k, true, 3500, threshold));
    assert(!key_step(&k, false, 4000, threshold));
    assert(!key_step(&k, false, 4040, threshold));
    assert(!key_step(&k, true, 4100, threshold));
    assert(!key_step(&k, false, 4120, threshold));
    assert(!key_step(&k, false, 4180, threshold));
    for (unsigned i = 0; i < threshold; i += 20)
        assert(!key_step(&k, true, 5000 + i, threshold));
    assert(key_step(&k, true, 5000 + threshold, threshold) == LONG_KEY);
    assert(!key_step(&k, true, 9000, threshold));
    assert(!key_step(&k, false, 9020, threshold));
    assert(!key_step(&k, false, 9060, threshold));
    assert(!key_step(&k, true, 9100, threshold));
    assert(!key_step(&k, true, 9160, threshold));
    assert(!key_step(&k, false, 9200, threshold));
    assert(key_step(&k, false, 9240, threshold) == SHORT_KEY);
}

static void check_setup(void)
{
    guided_wechat_device_state_t state = {0};
    for (unsigned mask = 0; mask < 32; ++mask) {
        state.auth_source = mask & 1 ? GUIDED_WECHAT_AUTH_STORAGE : GUIDED_WECHAT_AUTH_NONE;
        state.link_up = mask & 2;
        state.activated = mask & 4;
        state.cloud_online = mask & 8;
        state.pairing_state = mask & 16 ? GUIDED_WECHAT_PAIRING_IDLE : GUIDED_WECHAT_PAIRING_CONNECTING;
        assert(a100_setup_complete(&state) == (mask == 31));
    }
    state.auth_source = GUIDED_WECHAT_AUTH_COMPILED;
    assert(a100_setup_complete(&state));

    bool armed = false;
    for (int i = 0; i < 250; ++i) {
        assert(!keys_armed(false, false, false, &armed));
        assert(!keys_armed(false, true, true, &armed));
    }
    assert(!keys_armed(true, true, false, &armed));
    assert(!keys_armed(true, false, true, &armed));
    assert(keys_armed(true, false, false, &armed));
    assert(keys_armed(true, true, false, &armed));
    assert(!keys_armed(false, true, false, &armed));
}

static void check_chat_idle(void)
{
    chat_idle_timer_t timer = {0};
    assert(!chat_idle_expired(&timer, true, 100));
    assert(!chat_idle_expired(&timer, true, 30099));
    assert(chat_idle_expired(&timer, true, 30100));

    // Activity before expiry cancels the old deadline. A long answer must
    // leave the full 30 seconds for the next question.
    assert(!chat_idle_expired(&timer, false, 30200));
    assert(!chat_idle_expired(&timer, true, 31000));
    assert(!chat_idle_expired(&timer, false, 60999));
    assert(!chat_idle_expired(&timer, false, 101000));
    assert(!chat_idle_expired(&timer, true, 101020));
    assert(!chat_idle_expired(&timer, true, 131019));
    assert(chat_idle_expired(&timer, true, 131020));

    timer = (chat_idle_timer_t){0};
    assert(!chat_idle_expired(&timer, true, UINT32_MAX - 9999));
    assert(!chat_idle_expired(&timer, true, 19999));
    assert(chat_idle_expired(&timer, true, 20000));
}

int main(void)
{
    check_chat_idle();
    check_setup();
    assert(!shake_expired(3999, 1000));
    assert(shake_expired(4000, 1000));
    assert(!shake_expired(4000, 2500));
    assert(shake_expired(5500, 2500));
    assert(shake_expired(1999, UINT32_MAX - 1000));
    check_key(2000);
    check_key(3000);
    shake_t100 s = {0};
    for (int i = 0; i < 100; ++i) assert(!shake_step(&s, 65536 + i, i*20));
    for (int i = 0; i < 6; ++i) assert(!shake_step(&s, i%2 ? 30000 : 95000, 2000+i*420));
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 5; ++i)
            assert(shake_step(&s, i%2 ? 30000 : 95000, 5000+j*1000+i*100) == (i == 4));
}
