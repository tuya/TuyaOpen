#include "board_com_api.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"

// TKL's station-start callback connects automatically. Self-test must only listen.
OPERATE_RET stackchan_wifi_probe(uint16_t *count)
{
    if (!count) return OPRT_INVALID_PARM;
    *count = 0;
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    config.nvs_enable = 0;
    wifi_scan_config_t scan = {.scan_type = WIFI_SCAN_TYPE_PASSIVE};
    scan.scan_time.passive = 160;
    if (esp_netif_init() != ESP_OK) return OPRT_COM_ERROR;
    esp_err_t loop = esp_event_loop_create_default();
    if (loop != ESP_OK && loop != ESP_ERR_INVALID_STATE) return OPRT_COM_ERROR;
    esp_err_t err = esp_wifi_init(&config);
    if (err == ESP_OK) {
        err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
        if (!err) err = esp_wifi_set_mode(WIFI_MODE_STA);
        if (!err) err = esp_wifi_start();
        if (!err) {
            err = esp_wifi_scan_start(&scan, true);
            if (!err) err = esp_wifi_scan_get_ap_num(count);
            esp_wifi_clear_ap_list();
            esp_wifi_stop();
        }
        esp_wifi_deinit();
    }
    if (loop == ESP_OK) esp_event_loop_delete_default();
    return err == ESP_OK ? OPRT_OK : OPRT_COM_ERROR;
}
