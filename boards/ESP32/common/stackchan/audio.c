/**
 * @file audio.c
 * @brief AW88298 speaker and ES7210 microphone on the CoreS3 I2S bus.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */

// CoreS3 shares BCLK and WS between the ES7210 and AW88298.
#include "stackchan_internal.h"
#include "driver/i2s_std.h"
#include "tdl_audio_driver.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static i2s_chan_handle_t tx, rx;
static TaskHandle_t      worker;
static SemaphoreHandle_t stopped;
static TDL_AUDIO_MIC_CB  capture;
static uint8_t           volume = 20;
static bool              active;
static bool              amp_powered;
static bool              mic_enabled;

static OPERATE_RET amp(uint8_t reg, uint16_t value)
{
    uint8_t msg[] = {reg, value >> 8, value & 255};
    return sc_send(0x36, msg, sizeof(msg));
}

static OPERATE_RET codecs(void)
{
    // ES7210 slave I2S, 256 fs, ADC1/2, 16-bit stereo.
    const uint8_t init[][2] = {
        {0, 255},     {0, 0x41},    {1, 0x1f},    {6, 0},       {7, 0x20},    {8, 0x10}, {9, 0x30}, {10, 0x30},
        {0x20, 10},   {0x21, 42},   {0x22, 10},   {0x23, 42},   {2, 0xc1},    {4, 1},    {5, 0},    {0x11, 0x60},
        {0x40, 0x42}, {0x41, 0x70}, {0x42, 0x70}, {0x43, 0x16}, {0x44, 0x16}, {0x45, 0}, {0x46, 0}, {0x47, 0},
        {0x48, 0},    {0x49, 0},    {0x4a, 0},    {0x4b, 0},    {0x4c, 255},  {1, 0x14},
    };
    mic_enabled = true;
    for (unsigned i = 0; i < sizeof(init) / sizeof(init[0]); ++i)
        CHECK(sc_write(0x40, init[i][0], init[i][1]));
    amp_powered = true;
    CHECK(sc_update(AW, 2, 4, 4));
    tal_system_sleep(10);
    CHECK(amp(0x61, 0x0673));
    CHECK(amp(6, 0x14c3));
    CHECK(amp(12, 0x0064));
    CHECK(amp(5, 8));
    return amp(4, 0x4040);
}

static void record(void *unused)
{
    int16_t pcm[320];
    while (!ulTaskNotifyTake(pdTRUE, 0)) {
        size_t bytes = 0;
        if (i2s_channel_read(rx, pcm, sizeof(pcm), &bytes, 50) != ESP_OK)
            continue;
        for (size_t i = 0; i < bytes / 4; i++)
            pcm[i] = pcm[2 * i];
        if (bytes >= 4)
            capture(TDL_AUDIO_FRAME_FORMAT_PCM, TDL_AUDIO_STATUS_RECEIVING, (uint8_t *)pcm, bytes / 4 * 2);
    }
    xSemaphoreGive(stopped);
    vTaskDelete(NULL);
}

static OPERATE_RET power_down_codecs(void)
{
    OPERATE_RET rc = OPRT_OK;
    if (amp_powered) {
        // Once the rail is off, the amplifier can no longer acknowledge I2C.
        rc               = amp(4, 0x4000);
        OPERATE_RET rail = sc_update(AW, 2, 4, 0);
        amp_powered      = rail != OPRT_OK;
        if (rc == OPRT_OK)
            rc = rail;
    }
    if (mic_enabled) {
        OPERATE_RET mic = sc_write(0x40, 0, 255);
        mic_enabled     = mic != OPRT_OK;
        if (rc == OPRT_OK)
            rc = mic;
    }
    return rc;
}

static OPERATE_RET close_audio(TDD_AUDIO_HANDLE_T handle)
{
    if (worker) {
        if (xTaskGetCurrentTaskHandle() == worker)
            return OPRT_COM_ERROR;
        xTaskNotifyGive(worker);
        xSemaphoreTake(stopped, portMAX_DELAY);
        worker = NULL;
    }
    if (stopped) {
        vSemaphoreDelete(stopped);
        stopped = NULL;
    }
    active         = false;
    OPERATE_RET rc = power_down_codecs();
    if (rx) {
        i2s_channel_disable(rx);
        i2s_del_channel(rx);
        rx = NULL;
    }
    if (tx) {
        i2s_channel_disable(tx);
        i2s_del_channel(tx);
        tx = NULL;
    }
    return rc;
}

static OPERATE_RET open_audio(TDD_AUDIO_HANDLE_T handle, TDL_AUDIO_MIC_CB cb)
{
    if (active)
        return OPRT_COM_ERROR;
    // Retry incomplete shutdown before acquiring fresh channels.
    CHECK(power_down_codecs());
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    chan.auto_clear        = true;
    i2s_std_config_t cfg   = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = 0, .bclk = 34, .ws = 33, .dout = 13, .din = 14},
    };
    if (i2s_new_channel(&chan, &tx, &rx) || i2s_channel_init_std_mode(tx, &cfg) ||
        i2s_channel_init_std_mode(rx, &cfg) || i2s_channel_enable(tx) || i2s_channel_enable(rx))
        goto fail;
    if (codecs() != OPRT_OK)
        goto fail;
    active  = true;
    capture = cb;
    if (capture) {
        stopped = xSemaphoreCreateBinary();
        if (!stopped || xTaskCreate(record, "sc-mic", 4096, NULL, 4, &worker) != pdPASS)
            goto fail;
    }
    return OPRT_OK;
fail:
    close_audio(handle);
    return OPRT_COM_ERROR;
}

static OPERATE_RET play(TDD_AUDIO_HANDLE_T handle, uint8_t *data, uint32_t len)
{
    if (!tx || !active || !data || len % 2)
        return OPRT_INVALID_PARM;
    int16_t stereo[256];
    while (len) {
        unsigned count = len > 256 ? 128 : len / 2;
        for (unsigned i = 0; i < count; ++i) {
            int16_t sample;
            memcpy(&sample, data + i * 2, 2);
            stereo[2 * i] = stereo[2 * i + 1] = (int32_t)sample * volume / 100;
        }
        size_t bytes;
        if (i2s_channel_write(tx, stereo, count * 4, &bytes, 100) || bytes != count * 4)
            return OPRT_COM_ERROR;
        len -= count * 2;
        data += count * 2;
    }
    return OPRT_OK;
}

static OPERATE_RET configure(TDD_AUDIO_HANDLE_T handle, TDD_AUDIO_CMD_E cmd, void *arg)
{
    if (cmd != TDD_AUDIO_CMD_SET_VOLUME)
        return OPRT_NOT_SUPPORTED;
    if (!arg || *(uint8_t *)arg > 100)
        return OPRT_INVALID_PARM;
    volume = *(uint8_t *)arg;
    return OPRT_OK;
}

OPERATE_RET stackchan_audio_register(char *name)
{
    static TDD_AUDIO_INTFS_T ops  = {.open = open_audio, .close = close_audio, .play = play, .config = configure};
    static TDD_AUDIO_INFO_T  info = {.sample_rate = 16000, .sample_ch_num = 1, .sample_bits = 16, .sample_tm_ms = 10};
    return tdl_audio_driver_register(name, (TDD_AUDIO_HANDLE_T)&info, &ops, &info);
}
