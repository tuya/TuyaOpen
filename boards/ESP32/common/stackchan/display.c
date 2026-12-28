/**
 * @file display.c
 * @brief ILI9342 display and SD card sharing the CoreS3 SPI bus.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */

// ILI9342 native landscape, RGB565. GPIO35 doubles as SD MISO.
#include "stackchan_internal.h"
#include "driver/spi_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_vfs_fat.h"
#include "driver/sdspi_host.h"
#include "sdmmc_cmd.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_io.h"
#include "tdd_disp_esp_spi.h"

static esp_lcd_panel_io_handle_t io;

static SemaphoreHandle_t shared_spi;
static sdmmc_card_t     *card;

// GPIO35 cannot drive LCD D/C while the SD card drives MISO.
// Hold an exclusive lease until unmount. Display tasks wait for the lease.
OPERATE_RET stackchan_sd_mount(void)
{
    if (!shared_spi || xSemaphoreTake(shared_spi, 0) != pdTRUE)
        return OPRT_COM_ERROR;
    // A synchronous command drains any outstanding color DMA.
    if (esp_lcd_panel_io_tx_param(io, 0, NULL, 0) || gpio_set_direction(35, GPIO_MODE_INPUT))
        goto fail;
    sdmmc_host_t host                = SDSPI_HOST_DEFAULT();
    host.slot                        = SPI2_HOST;
    host.max_freq_khz                = 10000;
    sdspi_device_config_t slot       = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id                     = SPI2_HOST;
    slot.gpio_cs                     = STACKCHAN_SD_CS;
    esp_vfs_fat_mount_config_t mount = {.format_if_mount_failed = false, .max_files = 4};
    if (esp_vfs_fat_sdspi_mount("/sdcard", &host, &slot, &mount, &card) == ESP_OK)
        return OPRT_OK;
    card = NULL;
fail:
    gpio_set_direction(35, GPIO_MODE_OUTPUT);
    xSemaphoreGive(shared_spi);
    return OPRT_COM_ERROR;
}

OPERATE_RET stackchan_sd_unmount(void)
{
    if (!shared_spi || xSemaphoreGetMutexHolder(shared_spi) != xTaskGetCurrentTaskHandle() || !card)
        return OPRT_INVALID_PARM;
    if (esp_vfs_fat_sdcard_unmount("/sdcard", card))
        return OPRT_COM_ERROR;
    card = NULL;
    gpio_set_direction(STACKCHAN_SD_CS, GPIO_MODE_OUTPUT);
    gpio_set_level(STACKCHAN_SD_CS, 1);
    esp_err_t err = gpio_set_direction(35, GPIO_MODE_OUTPUT);
    xSemaphoreGive(shared_spi);
    return err == ESP_OK ? OPRT_OK : OPRT_COM_ERROR;
}

static esp_err_t power(esp_lcd_panel_t *panel, bool on)
{
    if (xSemaphoreTake(shared_spi, pdMS_TO_TICKS(500)) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    esp_err_t err = esp_lcd_panel_io_tx_param(io, on ? 0x29 : 0x28, NULL, 0);
    xSemaphoreGive(shared_spi);
    return err;
}

static esp_err_t draw(esp_lcd_panel_t *panel, int x, int y, int end_x, int end_y, const void *data)
{
    if (!data || x < 0 || y < 0 || x >= end_x || y >= end_y || end_x > 320 || end_y > 240)
        return ESP_ERR_INVALID_ARG;
    uint8_t cols[] = {x >> 8, x & 255, (end_x - 1) >> 8, (end_x - 1) & 255};
    uint8_t rows[] = {0, y, 0, end_y - 1};
    if (xSemaphoreTake(shared_spi, pdMS_TO_TICKS(500)) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    esp_err_t err = esp_lcd_panel_io_tx_param(io, 0x2a, cols, sizeof(cols));
    if (err == ESP_OK)
        err = esp_lcd_panel_io_tx_param(io, 0x2b, rows, sizeof(rows));
    if (err == ESP_OK)
        err = esp_lcd_panel_io_tx_color(io, 0x2c, data, (end_x - x) * (end_y - y) * 2);
    xSemaphoreGive(shared_spi);
    return err;
}

static esp_lcd_panel_t panel = {.draw_bitmap = draw, .disp_on_off = power};

OPERATE_RET stackchan_display_register(char *name)
{
    spi_bus_config_t spi = {
        .mosi_io_num     = 37,
        .sclk_io_num     = 36,
        .miso_io_num     = 35,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = 320 * 240 * 2,
    };
    esp_lcd_panel_io_spi_config_t cfg = {
        .dc_gpio_num       = 35,
        .cs_gpio_num       = 3,
        .pclk_hz           = 40000000,
        .lcd_cmd_bits      = 8,
        .lcd_param_bits    = 8,
        .trans_queue_depth = 2,
    };
    if (gpio_set_direction(STACKCHAN_SD_CS, GPIO_MODE_OUTPUT) || gpio_set_level(STACKCHAN_SD_CS, 1))
        return OPRT_COM_ERROR;
    if (spi_bus_initialize(SPI2_HOST, &spi, SPI_DMA_CH_AUTO))
        return OPRT_COM_ERROR;
    shared_spi = xSemaphoreCreateMutex();
    if (!shared_spi)
        goto fail;
    if (esp_lcd_new_panel_io_spi(SPI2_HOST, &cfg, &io))
        goto fail;
    const uint8_t format = 0x55, order = 8;
    if (esp_lcd_panel_io_tx_param(io, 0x11, NULL, 0))
        goto fail;
    tal_system_sleep(120);
    if (esp_lcd_panel_io_tx_param(io, 0x3a, &format, 1) || esp_lcd_panel_io_tx_param(io, 0x36, &order, 1) ||
        esp_lcd_panel_io_tx_param(io, 0x21, NULL, 0) || power(&panel, true))
        goto fail;
    TDD_DISP_ESP_LCD_CFG_T lcd = {
        .width     = 320,
        .height    = 240,
        .pixel_fmt = TUYA_PIXEL_FMT_RGB565,
        .rotation  = TUYA_DISPLAY_ROTATION_0,
        .is_swap   = true,
    };
    if (tdd_disp_esp_spi_register(name, io, &panel, &lcd) == OPRT_OK)
        return OPRT_OK;
fail:
    if (shared_spi)
        vSemaphoreDelete(shared_spi);
    shared_spi = NULL;
    if (io)
        esp_lcd_panel_io_del(io);
    io = NULL;
    spi_bus_free(SPI2_HOST);
    return OPRT_COM_ERROR;
}
