#include "pair_store.h"
#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "pair_store";

#define NVS_NS  "pair"
#define NVS_KEY "peer_mac"

esp_err_t pair_store_load(uint8_t out_mac[6])
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) return err;   // namespace inexistente = ESP_ERR_NVS_NOT_FOUND

    size_t len = 6;
    err = nvs_get_blob(h, NVS_KEY, out_mac, &len);
    nvs_close(h);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "MAC: %02x:%02x:%02x:%02x:%02x:%02x",
                 out_mac[0], out_mac[1], out_mac[2],
                 out_mac[3], out_mac[4], out_mac[5]);
    }
    return err;
}

esp_err_t pair_store_save(const uint8_t mac[6])
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    err = nvs_set_blob(h, NVS_KEY, mac, 6);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

esp_err_t pair_store_clear(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    err = nvs_erase_key(h, NVS_KEY);
    if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) err = nvs_commit(h);
    nvs_close(h);
    return err;
}
