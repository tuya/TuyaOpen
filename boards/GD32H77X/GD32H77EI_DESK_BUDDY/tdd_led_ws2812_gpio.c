/**
 * @file tdd_led_ws2812_gpio.c
 * @brief GPIO bit-banged WS2812 LED chain driver.
 *
 * One physical WS2812 chain is shared by multiple TDL LED devices. Each TDL
 * device owns one pixel index, while every update retransmits the complete
 * chain state so writing one pixel does not disturb the others.
 *
 * DWT cycle timing keeps the WS2812 bit pulses independent of TKL call
 * overhead. GPIO toggling remains in this driver so the application only sees
 * TDL LED on/off/breath APIs.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#include "tdd_led_ws2812_gpio.h"

#include <string.h>

#include "tal_api.h"
#include "tdl_led_driver.h"
#include "gd32h77x_78x.h"
#include "tkl_gpio.h"
#include "tkl_system.h"

#define WS2812_T0H_NS          400U
#define WS2812_T1H_NS          800U
#define WS2812_PERIOD_NS       1250U
#define WS2812_FRAME_GAP_MS    10U
#define WS2812_LEVEL_MAX       100U

#define WS2812_RAMFUNC \
    __attribute__((section(".ramfunc"), noinline, used))

#define WS2812_DWT_CTRL        (*(volatile uint32_t *)UINT32_C(0xE0001000))
#define WS2812_DWT_CYCCNT      (*(volatile uint32_t *)UINT32_C(0xE0001004))
#define WS2812_DEMCR           (*(volatile uint32_t *)UINT32_C(0xE000EDFC))
#define WS2812_DEMCR_TRCENA    (UINT32_C(1) << 24)
#define WS2812_DWT_CYCCNTENA   (UINT32_C(1) << 0)
#define WS2812_DWT_LAR         (*(volatile uint32_t *)UINT32_C(0xE0001FB0))

typedef struct {
    uint8_t red;
    uint8_t green;
    uint8_t blue;
} WS2812_PIXEL_T;

struct TDD_LED_WS2812_GPIO_CHAIN_T {
    TDD_LED_WS2812_GPIO_CHAIN_CFG_T cfg;
    WS2812_PIXEL_T *pixels;
    MUTEX_HANDLE mutex;
    uint32_t gpio_port;
    uint32_t gpio_mask;
    uint32_t t0h_cycles;
    uint32_t t1h_cycles;
    uint32_t period_cycles;
    uint32_t last_frame_ms;
    uint8_t open_count;
    bool timing_ready;
    bool frame_sent;
};

typedef struct {
    TDD_LED_WS2812_GPIO_CHAIN_T *chain;
    TDD_LED_WS2812_GPIO_PIXEL_CFG_T cfg;
    uint8_t level;
    bool is_on;
} WS2812_DEVICE_T;

static uint32_t __ws2812_ns_to_cycles(uint32_t cpu_hz, uint32_t ns)
{
    return (uint32_t)(((uint64_t)cpu_hz * ns + 999999999ULL) /
                      1000000000ULL);
}

static OPERATE_RET __ws2812_encode_color(const TDD_LED_WS2812_GPIO_CHAIN_T *chain,
                                         const WS2812_PIXEL_T *pixel, uint8_t data[3])
{
    switch (chain->cfg.order) {
    case TDD_LED_WS2812_GPIO_ORDER_RGB:
        data[0] = pixel->red; data[1] = pixel->green; data[2] = pixel->blue;
        break;
    case TDD_LED_WS2812_GPIO_ORDER_RBG:
        data[0] = pixel->red; data[1] = pixel->blue; data[2] = pixel->green;
        break;
    case TDD_LED_WS2812_GPIO_ORDER_GRB:
        data[0] = pixel->green; data[1] = pixel->red; data[2] = pixel->blue;
        break;
    case TDD_LED_WS2812_GPIO_ORDER_GBR:
        data[0] = pixel->green; data[1] = pixel->blue; data[2] = pixel->red;
        break;
    case TDD_LED_WS2812_GPIO_ORDER_BRG:
        data[0] = pixel->blue; data[1] = pixel->red; data[2] = pixel->green;
        break;
    case TDD_LED_WS2812_GPIO_ORDER_BGR:
        data[0] = pixel->blue; data[1] = pixel->green; data[2] = pixel->red;
        break;
    default:
        return OPRT_INVALID_PARM;
    }
    return OPRT_OK;
}

static void WS2812_RAMFUNC __ws2812_write_byte(TDD_LED_WS2812_GPIO_CHAIN_T *chain,
                                                uint8_t value)
{
    for (uint8_t mask = 0x80U; mask != 0U; mask >>= 1) {
        uint32_t high_cycles = (value & mask) != 0U ? chain->t1h_cycles : chain->t0h_cycles;
        uint32_t start;

        GPIO_BOP(chain->gpio_port) = chain->gpio_mask;
        start = WS2812_DWT_CYCCNT;
        while ((uint32_t)(WS2812_DWT_CYCCNT - start) < high_cycles) {
            __asm volatile ("nop");
        }
        GPIO_BC(chain->gpio_port) = chain->gpio_mask;
        while ((uint32_t)(WS2812_DWT_CYCCNT - start) < chain->period_cycles) {
            __asm volatile ("nop");
        }
    }
}

static OPERATE_RET __ws2812_flush(TDD_LED_WS2812_GPIO_CHAIN_T *chain)
{
    uint32_t irq_mask;
    uint32_t now;

    if (chain == NULL || !chain->timing_ready) {
        return OPRT_RESOURCE_NOT_READY;
    }

    /* The first frame has no predecessor. Every later frame must start at
     * least 10 ms after the previous frame; otherwise the board's WS2812 can
     * latch the first frame incorrectly. */
    now = tkl_system_get_millisecond();
    if (chain->frame_sent) {
        uint32_t elapsed = now - chain->last_frame_ms;
        if (elapsed < WS2812_FRAME_GAP_MS) {
            tal_system_sleep(WS2812_FRAME_GAP_MS - elapsed);
        }
    }

    /* One WS2812 frame is only a few tens of us; protect it from ISR-induced
     * bit distortion. */
    irq_mask = tkl_system_enter_critical();
    for (uint8_t index = 0U; index < chain->cfg.pixel_count; ++index) {
        uint8_t data[3];
        OPERATE_RET rt = __ws2812_encode_color(chain, &chain->pixels[index], data);

        if (rt != OPRT_OK) {
            tkl_system_exit_critical(irq_mask);
            return rt;
        }

        __ws2812_write_byte(chain, data[0]);
        __ws2812_write_byte(chain, data[1]);
        __ws2812_write_byte(chain, data[2]);
    }
    tkl_system_exit_critical(irq_mask);

    chain->last_frame_ms = tkl_system_get_millisecond();
    chain->frame_sent = true;
    return OPRT_OK;
}

static OPERATE_RET __ws2812_flush_off(TDD_LED_WS2812_GPIO_CHAIN_T *chain)
{
    OPERATE_RET rt = __ws2812_flush(chain);
    if (rt != OPRT_OK) {
        return rt;
    }

    /* Full-zero frames are the most sensitive to a missed reset/latch on this
     * board. Send the same off frame twice so the visible final state is off. */
    return __ws2812_flush(chain);
}

static void __ws2812_update_pixel(WS2812_DEVICE_T *device, bool is_on)
{
    WS2812_PIXEL_T *pixel = &device->chain->pixels[device->cfg.pixel_index];

    if (!is_on || device->level == 0U) {
        pixel->red = 0U;
        pixel->green = 0U;
        pixel->blue = 0U;
        return;
    }

    pixel->red = (uint8_t)((uint16_t)device->cfg.red * device->level / WS2812_LEVEL_MAX);
    pixel->green = (uint8_t)((uint16_t)device->cfg.green * device->level / WS2812_LEVEL_MAX);
    pixel->blue = (uint8_t)((uint16_t)device->cfg.blue * device->level / WS2812_LEVEL_MAX);
}

static void __ws2812_timing_init(TDD_LED_WS2812_GPIO_CHAIN_T *chain)
{
    WS2812_DEMCR |= WS2812_DEMCR_TRCENA;
    WS2812_DWT_LAR = UINT32_C(0xC5ACCE55);
    WS2812_DWT_CTRL |= WS2812_DWT_CYCCNTENA;
    chain->t0h_cycles = __ws2812_ns_to_cycles(chain->cfg.cpu_hz, WS2812_T0H_NS);
    chain->t1h_cycles = __ws2812_ns_to_cycles(chain->cfg.cpu_hz, WS2812_T1H_NS);
    chain->period_cycles = __ws2812_ns_to_cycles(chain->cfg.cpu_hz, WS2812_PERIOD_NS);
    chain->timing_ready = true;
}

static OPERATE_RET __ws2812_open(TDD_LED_HANDLE_T handle)
{
    WS2812_DEVICE_T *device = (WS2812_DEVICE_T *)handle;
    TDD_LED_WS2812_GPIO_CHAIN_T *chain = NULL;
    const TUYA_GPIO_BASE_CFG_T gpio_cfg = {
        .mode = TUYA_GPIO_PUSH_PULL,
        .direct = TUYA_GPIO_OUTPUT,
        .level = TUYA_GPIO_LEVEL_LOW,
    };
    OPERATE_RET rt = OPRT_OK;

    if (device == NULL || device->chain == NULL) {
        return OPRT_INVALID_PARM;
    }
    chain = device->chain;

    tal_mutex_lock(chain->mutex);
    if (chain->open_count == 0U) {
        rt = tkl_gpio_init(chain->cfg.pin, &gpio_cfg);
        if (rt != OPRT_OK) {
            tal_mutex_unlock(chain->mutex);
            return rt;
        }
        /* WS2812 runs below 1 MHz; a slower edge reduces ringing on the
         * unbuffered PE7 data trace without affecting the pulse timings. */
        gpio_output_options_set(chain->gpio_port, GPIO_OTYPE_PP,
                                GPIO_OSPEED_12MHZ, chain->gpio_mask);

        memset(chain->pixels, 0, sizeof(*chain->pixels) * chain->cfg.pixel_count);
        __ws2812_timing_init(chain);
        rt = __ws2812_flush_off(chain);
        if (rt != OPRT_OK) {
            chain->timing_ready = false;
            (void)tkl_gpio_deinit(chain->cfg.pin);
            tal_mutex_unlock(chain->mutex);
            return rt;
        }
    }

    chain->open_count++;
    device->level = WS2812_LEVEL_MAX;
    device->is_on = false;
    tal_mutex_unlock(chain->mutex);
    return OPRT_OK;
}

static OPERATE_RET __ws2812_set(TDD_LED_HANDLE_T handle, bool is_on)
{
    WS2812_DEVICE_T *device = (WS2812_DEVICE_T *)handle;
    OPERATE_RET rt;

    if (device == NULL || device->chain == NULL) {
        return OPRT_INVALID_PARM;
    }

    tal_mutex_lock(device->chain->mutex);
    if (device->chain->open_count == 0U || !device->chain->timing_ready) {
        tal_mutex_unlock(device->chain->mutex);
        return OPRT_RESOURCE_NOT_READY;
    }

    if (is_on) {
        device->level = WS2812_LEVEL_MAX;
    }
    __ws2812_update_pixel(device, is_on);
    rt = is_on ? __ws2812_flush(device->chain) : __ws2812_flush_off(device->chain);
    if (rt == OPRT_OK) {
        device->is_on = is_on;
    }
    tal_mutex_unlock(device->chain->mutex);
    return rt;
}

static OPERATE_RET __ws2812_set_level(TDD_LED_HANDLE_T handle, uint8_t level)
{
    WS2812_DEVICE_T *device = (WS2812_DEVICE_T *)handle;
    OPERATE_RET rt = OPRT_OK;

    if (device == NULL || device->chain == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (level > WS2812_LEVEL_MAX) {
        level = WS2812_LEVEL_MAX;
    }

    tal_mutex_lock(device->chain->mutex);
    if (device->chain->open_count == 0U || !device->chain->timing_ready) {
        tal_mutex_unlock(device->chain->mutex);
        return OPRT_RESOURCE_NOT_READY;
    }

    device->level = level;
    __ws2812_update_pixel(device, level > 0U);
    rt = level > 0U ? __ws2812_flush(device->chain) : __ws2812_flush_off(device->chain);
    if (rt == OPRT_OK) {
        device->is_on = level > 0U;
    }
    tal_mutex_unlock(device->chain->mutex);
    return rt;
}

static OPERATE_RET __ws2812_close(TDD_LED_HANDLE_T handle)
{
    WS2812_DEVICE_T *device = (WS2812_DEVICE_T *)handle;
    TDD_LED_WS2812_GPIO_CHAIN_T *chain = NULL;
    OPERATE_RET rt = OPRT_OK;

    if (device == NULL || device->chain == NULL) {
        return OPRT_INVALID_PARM;
    }
    chain = device->chain;

    tal_mutex_lock(chain->mutex);
    if (chain->open_count == 0U) {
        tal_mutex_unlock(chain->mutex);
        return OPRT_OK;
    }

    __ws2812_update_pixel(device, false);
    if (chain->timing_ready) {
        rt = __ws2812_flush_off(chain);
    }

    chain->open_count--;
    if (chain->open_count == 0U) {
        chain->timing_ready = false;
        (void)tkl_gpio_deinit(chain->cfg.pin);
    }
    device->is_on = false;
    tal_mutex_unlock(chain->mutex);
    return rt;
}

TDD_LED_WS2812_GPIO_CHAIN_T *tdd_led_ws2812_gpio_chain_create(
    const TDD_LED_WS2812_GPIO_CHAIN_CFG_T *cfg)
{
    static const uint32_t ports[] = {
        GPIOA, GPIOB, GPIOC, GPIOD, GPIOE, GPIOF, GPIOG, GPIOH, GPIOJ, GPIOK,
    };
    TDD_LED_WS2812_GPIO_CHAIN_T *chain = NULL;

    if (cfg == NULL || cfg->pixel_count == 0U || cfg->cpu_hz == 0U ||
        cfg->order > TDD_LED_WS2812_GPIO_ORDER_BGR ||
        cfg->pin >= TUYA_GPIO_NUM_MAX ||
        (cfg->pin / 16U) >= sizeof(ports) / sizeof(ports[0])) {
        return NULL;
    }

    chain = (TDD_LED_WS2812_GPIO_CHAIN_T *)tal_malloc(sizeof(*chain));
    if (chain == NULL) {
        return NULL;
    }
    memset(chain, 0, sizeof(*chain));
    chain->cfg = *cfg;
    chain->gpio_port = ports[cfg->pin / 16U];
    chain->gpio_mask = (uint32_t)1U << (cfg->pin % 16U);
    chain->pixels = (WS2812_PIXEL_T *)tal_malloc(sizeof(*chain->pixels) * cfg->pixel_count);
    if (chain->pixels == NULL) {
        tal_free(chain);
        return NULL;
    }
    memset(chain->pixels, 0, sizeof(*chain->pixels) * cfg->pixel_count);

    if (tal_mutex_create_init(&chain->mutex) != OPRT_OK) {
        tal_free(chain->pixels);
        tal_free(chain);
        return NULL;
    }
    return chain;
}

OPERATE_RET tdd_led_ws2812_gpio_register(TDD_LED_WS2812_GPIO_CHAIN_T *chain,
                                         char *dev_name,
                                         const TDD_LED_WS2812_GPIO_PIXEL_CFG_T *cfg)
{
    WS2812_DEVICE_T *device;
    TDD_LED_INTFS_T intfs = {0};
    OPERATE_RET rt;

    if (chain == NULL || chain->mutex == NULL || chain->pixels == NULL ||
        dev_name == NULL || cfg == NULL || cfg->pixel_index >= chain->cfg.pixel_count) {
        return OPRT_INVALID_PARM;
    }

    device = (WS2812_DEVICE_T *)tal_malloc(sizeof(*device));
    if (device == NULL) {
        return OPRT_MALLOC_FAILED;
    }
    memset(device, 0, sizeof(*device));
    device->chain = chain;
    device->cfg = *cfg;
    device->level = WS2812_LEVEL_MAX;

    intfs.led_open = __ws2812_open;
    intfs.led_set = __ws2812_set;
    intfs.led_close = __ws2812_close;
    intfs.led_set_level = __ws2812_set_level;

    rt = tdl_led_driver_register(dev_name, (TDD_LED_HANDLE_T)device, &intfs);
    if (rt != OPRT_OK) {
        tal_free(device);
    }
    return rt;
}
