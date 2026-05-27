#include <stdio.h>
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

static const char *TAG = "main";

// Peer MAC do receptor (RX) hardcoded — V0, Plano 2 troca por pair_store.
// Ajuste conforme o MAC real do módulo RX.
#define WIFI_CHANNEL   6
static const uint8_t PEER_MAC[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

// Loop de TX: consome frames da pipeline e envia via link_transport.
// Pinado no Core 1; stack 6144 B (tx_loop usa buf[250] + vsnprintf).
static void tx_loop(void *arg) {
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

// Loop de métricas: imprime snapshot a cada 10 s no Core 1.
static void metrics_loop(void *arg) {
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

void app_main(void) {
    ESP_LOGI(TAG, "TX V0 boot");

    bool peer_is_broadcast = true;
    for (int i = 0; i < 6; i++) {
        if (PEER_MAC[i] != 0xFF) { peer_is_broadcast = false; break; }
    }
    if (peer_is_broadcast) {
        ESP_LOGW(TAG, "PEER_MAC=FF:FF:FF:FF:FF:FF (broadcast) — vídeo vai vazar para "
                       "todos no canal %u. Ajuste em app_main.c antes de uso real.",
                       WIFI_CHANNEL);
    }

    app_state_init();
    metrics_init();
    app_state_set_link(LINK_INIT);

    // NVS centralizado aqui — pair_store (Plano 2) reusará sem double-init.
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    // Event loop default exigido pelo Wi-Fi (esp_wifi_init em IDF v5).
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_ERROR_CHECK(link_transport_init(PEER_MAC, WIFI_CHANNEL));
    ESP_ERROR_CHECK(camera_pipeline_init());
    ESP_ERROR_CHECK(camera_pipeline_start());

    app_state_set_link(LINK_RUNNING);
    ESP_LOGI(TAG, "RUNNING");

    // Issue 4: stack 6144 (folga para vsnprintf + buf[250] + frag_codec).
    xTaskCreatePinnedToCore(tx_loop,      "tx",      6144, NULL, configMAX_PRIORITIES - 4, NULL, 1);
    xTaskCreatePinnedToCore(metrics_loop, "metrics", 3072, NULL, tskIDLE_PRIORITY + 1,     NULL, 1);
}
