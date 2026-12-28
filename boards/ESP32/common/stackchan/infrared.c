/**
 * @file infrared.c
 * @brief StackChan infrared pulse transmission and capture.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */

#include "stackchan_internal.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_rx.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define MAX_PULSES 96

OPERATE_RET stackchan_ir_send(const stackchan_pulse_t *pulses, size_t count)
{
    if (!pulses || !count || count > MAX_PULSES)
        return OPRT_INVALID_PARM;
    rmt_symbol_word_t words[MAX_PULSES];
    uint32_t          duration = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!pulses[i].mark_us || !pulses[i].space_us || pulses[i].mark_us > 32767 || pulses[i].space_us > 32767)
            return OPRT_INVALID_PARM;
        words[i] = (rmt_symbol_word_t){
            .level0 = 1, .duration0 = pulses[i].mark_us, .level1 = 0, .duration1 = pulses[i].space_us};
        duration += pulses[i].mark_us + pulses[i].space_us;
    }
    rmt_tx_channel_config_t cfg = {
        .gpio_num          = STACKCHAN_IR_TX,
        .clk_src           = RMT_CLK_SRC_DEFAULT,
        .resolution_hz     = 1000000,
        .mem_block_symbols = 48,
        .trans_queue_depth = 1,
    };
    rmt_carrier_config_t      carrier = {.frequency_hz = 38000, .duty_cycle = 0.33f};
    rmt_copy_encoder_config_t enc_cfg = {};
    rmt_transmit_config_t     trans   = {0};
    rmt_channel_handle_t      ch      = NULL;
    rmt_encoder_handle_t      enc     = NULL;
    OPERATE_RET               rc      = OPRT_COM_ERROR;
    if (rmt_new_tx_channel(&cfg, &ch))
        return rc;
    if (rmt_apply_carrier(ch, &carrier) || rmt_new_copy_encoder(&enc_cfg, &enc) || rmt_enable(ch))
        goto out;
    if (!rmt_transmit(ch, enc, words, count * sizeof(*words), &trans) &&
        !rmt_tx_wait_all_done(ch, duration / 1000 + 100))
        rc = OPRT_OK;
    rmt_disable(ch);
out:
    if (enc)
        rmt_del_encoder(enc);
    rmt_del_channel(ch);
    return rc;
}

static bool received(rmt_channel_handle_t ch, const rmt_rx_done_event_data_t *event, void *ctx)
{
    BaseType_t wake = pdFALSE;
    size_t     n    = event->num_symbols;
    xQueueSendFromISR((QueueHandle_t)ctx, &n, &wake);
    return wake == pdTRUE;
}

OPERATE_RET stackchan_ir_receive(stackchan_pulse_t *pulses, size_t *count, uint32_t timeout_ms)
{
    if (!pulses || !count || !*count || !timeout_ms)
        return OPRT_INVALID_PARM;
    size_t capacity = *count, n = 0;
    *count = 0;
    rmt_symbol_word_t       words[MAX_PULSES];
    rmt_rx_channel_config_t cfg = {
        .gpio_num          = STACKCHAN_IR_RX,
        .clk_src           = RMT_CLK_SRC_DEFAULT,
        .resolution_hz     = 1000000,
        .mem_block_symbols = MAX_PULSES,
    };
    rmt_receive_config_t     range     = {.signal_range_min_ns = 1000, .signal_range_max_ns = 12000000};
    rmt_rx_event_callbacks_t callbacks = {.on_recv_done = received};
    QueueHandle_t            q         = xQueueCreate(1, sizeof(size_t));
    if (!q)
        return OPRT_MALLOC_FAILED;
    OPERATE_RET          rc = OPRT_COM_ERROR;
    rmt_channel_handle_t ch = NULL;
    if (rmt_new_rx_channel(&cfg, &ch) || rmt_rx_register_event_callbacks(ch, &callbacks, q) || rmt_enable(ch))
        goto out;
    if (rmt_receive(ch, words, sizeof(words), &range)) {
        rmt_disable(ch);
        goto out;
    }
    rc = OPRT_TIMEOUT;
    if (xQueueReceive(q, &n, pdMS_TO_TICKS(timeout_ms)) && n && n <= capacity && n < MAX_PULSES) {
        for (size_t i = 0; i < n; ++i) {
            pulses[i].mark_us  = words[i].duration0;
            pulses[i].space_us = words[i].duration1;
        }
        *count = n;
        rc     = OPRT_OK;
    }
    rmt_disable(ch);
out:
    if (ch)
        rmt_del_channel(ch);
    vQueueDelete(q);
    return rc;
}
