#include "link_transport.h"
#include "frag_codec.h"
#include "metrics.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_now.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "link";
static uint8_t s_peer_mac[6];
static uint8_t s_seq = 0;
static volatile bool s_initialized = false;

// V0: sem on_send_cb. Contamos fragmentos no momento do enqueue em
// link_transport_send_video_frame (Task 10). O delivery real só vai
// ser observável quando o RX existir (Plano 2 / Plano 3).

esp_err_t link_transport_init(const uint8_t peer_mac[6], uint8_t channel) {
    if (s_initialized) return ESP_OK;

    // NVS é requisito para Wi-Fi
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    // Wi-Fi STA sem associar
    wifi_init_config_t wc = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wc));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE));

    // ESP-NOW
    ESP_ERROR_CHECK(esp_now_init());

    memcpy(s_peer_mac, peer_mac, 6);
    esp_now_peer_info_t peer = {
        .channel = channel,
        .ifidx   = WIFI_IF_STA,
        .encrypt = false,     // V0: sem encriptação
    };
    memcpy(peer.peer_addr, s_peer_mac, 6);
    ESP_ERROR_CHECK(esp_now_add_peer(&peer));

    ESP_LOGI(TAG, "link pronto canal=%u peer=%02x:%02x:%02x:%02x:%02x:%02x",
        channel, peer_mac[0], peer_mac[1], peer_mac[2],
        peer_mac[3], peer_mac[4], peer_mac[5]);
    s_initialized = true;
    return ESP_OK;
}

esp_err_t link_transport_send_video_frame(
    uint16_t frame_id, const uint8_t *jpeg, size_t jpeg_len, uint32_t tx_ts_ms
) {
    // Implementado na Task 10.
    (void)frame_id; (void)jpeg; (void)jpeg_len; (void)tx_ts_ms;
    return ESP_FAIL;
}
