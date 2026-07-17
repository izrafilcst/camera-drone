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
#include "control_bus.h"
#include "body.h"
#include "control_source_bench.h"
#include "camera_pipeline.h"
#include "link_transport.h"
#include "pair_store.h"
#include "pairing_ble.h"
#include "brain_config.h"

static const char *TAG = "main";

#define WIFI_CHANNEL   6
#define PAIRING_PIN    1234U   // Altere antes de uso em produção

// Bancada: fixa o MAC STA do RX e pula o BLE de pareamento (só afeta o path de vídeo).
#define RX_MAC_HARDCODED  { 0x3C, 0xDC, 0x75, 0x62, 0x1F, 0x3C }

// ---------------------------------------------------------------------------
// CÉREBRO: lê o setpoint da fonte ativa e aplica no corpo; failsafe se stale.
// ---------------------------------------------------------------------------
static void brain_loop(void *arg) {
    const body_iface_t *body = (const body_iface_t *)arg;
    control_command_t cmd;
    while (1) {
        uint32_t now = (uint32_t)(esp_timer_get_time() / 1000ULL);
        if (control_bus_read_active(&cmd, now, CONTROL_TIMEOUT_MS)) {
            body->apply(&cmd);                 // setpoint fresco
        } else {
            body->safe();                      // FAILSAFE: cérebro detecta, corpo define
        }
        vTaskDelay(pdMS_TO_TICKS(CONTROL_PERIOD_MS));
    }
}

// ---------------------------------------------------------------------------
// OLHOS (path de vídeo V0): só sobe se houver câmera. Preservado da fatia TX.
// ---------------------------------------------------------------------------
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

static void video_bringup(void) {
    uint8_t peer_mac[6];
#ifdef RX_MAC_HARDCODED
    uint8_t hard[6] = RX_MAC_HARDCODED;
    memcpy(peer_mac, hard, sizeof(peer_mac));
    ESP_LOGW(TAG, "RX MAC HARDCODED (bancada): %02x:%02x:%02x:%02x:%02x:%02x",
             peer_mac[0], peer_mac[1], peer_mac[2],
             peer_mac[3], peer_mac[4], peer_mac[5]);
#else
    esp_err_t err = pair_store_load(peer_mac);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "Sem pareamento. Iniciando BLE (PIN: %u) ...", PAIRING_PIN);
        app_state_set_link(LINK_PAIRING);
        ESP_ERROR_CHECK(pairing_ble_start(PAIRING_PIN));
        err = pairing_ble_wait(peer_mac, 120000);
        pairing_ble_stop();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Pareamento nao concluido — reiniciando.");
            esp_restart();
        }
        ESP_ERROR_CHECK(pair_store_save(peer_mac));
    }
#endif
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(link_transport_init(peer_mac, WIFI_CHANNEL));
    ESP_ERROR_CHECK(camera_pipeline_start());
    xTaskCreatePinnedToCore(tx_loop,      "tx",      6144, NULL, configMAX_PRIORITIES - 4, NULL, 1);
    xTaskCreatePinnedToCore(metrics_loop, "metrics", 3072, NULL, tskIDLE_PRIORITY + 1,     NULL, 1);
    ESP_LOGI(TAG, "olhos ON — video path ativo (RX canal %d)", WIFI_CHANNEL);
}

// ---------------------------------------------------------------------------
void app_main(void) {
    ESP_LOGI(TAG, "Modulo Cerebro boot");

    app_state_init();
    metrics_init();
    control_bus_init();
    app_state_set_link(LINK_INIT);

    // NVS centralizado — pair_store e BLE reutilizam sem double-init.
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    // Corpo ativo (compile-time nesta fatia).
    const body_iface_t *body = body_active();
    ESP_ERROR_CHECK(body->init());
    const body_descriptor_t *d = body->describe();
    ESP_LOGI(TAG, "corpo: %s (schema v%u, %u eixos)", d->name, d->schema_version, d->n_axes);

    // OLHOS opcionais: init NÃO-fatal. Sem sensor, segue só com controle.
    if (camera_pipeline_init() == ESP_OK && camera_pipeline_present()) {
        video_bringup();
    } else {
        ESP_LOGW(TAG, "sem olhos — operando so com controle");
    }

    // Fonte ativa + cérebro.
    ESP_ERROR_CHECK(control_source_bench_start());
    app_state_set_link(LINK_RUNNING);
    xTaskCreatePinnedToCore(brain_loop, "brain", 4096, (void *)body,
                            configMAX_PRIORITIES - 4, NULL, 1);

    ESP_LOGI(TAG, "RUNNING — cerebro ativo (fonte=bench, corpo=%s)", d->name);
}
