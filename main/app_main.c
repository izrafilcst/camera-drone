#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "nvs_flash.h"

#include "app_state.h"
#include "metrics.h"
#include "camera_pipeline.h"
#include "link_transport.h"
#include "pair_store.h"
#include "pairing_ble.h"

static const char *TAG = "main";

#define WIFI_CHANNEL   6
#define PAIRING_PIN    1234U   // Altere antes de uso em produção

// Bancada: fixa o MAC STA do RX e pula o BLE de pareamento.
// Pegue o MAC no log de boot do RX: esp_read_mac(mac, ESP_MAC_WIFI_STA).
// Comente esta linha para voltar ao fluxo de pareamento BLE.
#define RX_MAC_HARDCODED  { 0x3C, 0xDC, 0x75, 0x62, 0x1F, 0x3C }

static void tx_loop(void *arg)
{
    (void)arg;
    uint16_t frame_id = 0;

    while (1) {
        camera_fb_t *fb = camera_pipeline_take_latest();
        if (!fb) {
            vTaskDelay(pdMS_TO_TICKS(1));
            continue;
        }

        uint32_t ts_ms = (uint32_t)(esp_timer_get_time() / 1000ULL);
        esp_err_t err = link_transport_send_video_frame(frame_id, fb->buf, fb->len, ts_ms);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "send_video_frame frame=%u err=0x%x", frame_id, err);
        }

        camera_pipeline_return(fb);
        frame_id++;
    }
}

static void metrics_loop(void *arg)
{
    (void)arg;
    char buf[128];
    int64_t t0 = esp_timer_get_time();

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        float elapsed = (float)(esp_timer_get_time() - t0) / 1e6f;
        metrics_render(buf, sizeof(buf), elapsed);
        ESP_LOGI(TAG, "%s", buf);
        t0 = esp_timer_get_time();
        metrics_reset();
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "TX V0 boot");

    app_state_init();
    metrics_init();
    app_state_set_link(LINK_INIT);

    // NVS centralizado — pair_store e BLE reutilizam sem double-init.
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    // Carrega MAC do receptor; se não existir, entra no fluxo BLE de pareamento.
    uint8_t peer_mac[6];
#ifdef RX_MAC_HARDCODED
    // Modo bancada: MAC do RX fixo, BLE desativado.
    uint8_t hard[6] = RX_MAC_HARDCODED;
    memcpy(peer_mac, hard, sizeof(peer_mac));
    ESP_LOGW(TAG, "RX MAC HARDCODED — BLE desativado (modo bancada): "
             "%02x:%02x:%02x:%02x:%02x:%02x",
             peer_mac[0], peer_mac[1], peer_mac[2],
             peer_mac[3], peer_mac[4], peer_mac[5]);
#else
    err = pair_store_load(peer_mac);
    if (err != ESP_OK) {
        if (err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(TAG, "pair_store_load err=0x%x — iniciando pareamento", err);
        }
        ESP_LOGI(TAG, "Sem pareamento gravado. Iniciando BLE (PIN: %u) ...", PAIRING_PIN);
        ESP_LOGI(TAG, "Conecte o modulo RX ao 'CAM-TX' e siga o fluxo de pareamento.");

        app_state_set_link(LINK_PAIRING);
        ESP_ERROR_CHECK(pairing_ble_start(PAIRING_PIN));

        err = pairing_ble_wait(peer_mac, 120000);   // 2 min para o RX conectar e parear
        pairing_ble_stop();

        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Pareamento nao concluido em 2 min — reiniciando.");
            esp_restart();
        }

        ESP_ERROR_CHECK(pair_store_save(peer_mac));
        ESP_LOGI(TAG, "Pareamento gravado: %02x:%02x:%02x:%02x:%02x:%02x",
                 peer_mac[0], peer_mac[1], peer_mac[2],
                 peer_mac[3], peer_mac[4], peer_mac[5]);
    }
#endif

    // Event loop default exigido pelo Wi-Fi (esp_wifi_init em IDF v5).
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_ERROR_CHECK(link_transport_init(peer_mac, WIFI_CHANNEL));
    ESP_ERROR_CHECK(camera_pipeline_init());
    ESP_ERROR_CHECK(camera_pipeline_start());

    app_state_set_link(LINK_RUNNING);
    ESP_LOGI(TAG, "RUNNING — RX %02x:%02x:%02x:%02x:%02x:%02x canal %d",
             peer_mac[0], peer_mac[1], peer_mac[2],
             peer_mac[3], peer_mac[4], peer_mac[5],
             WIFI_CHANNEL);

    xTaskCreatePinnedToCore(tx_loop,      "tx",      6144, NULL, configMAX_PRIORITIES - 4, NULL, 1);
    xTaskCreatePinnedToCore(metrics_loop, "metrics", 3072, NULL, tskIDLE_PRIORITY + 1,     NULL, 1);
}
