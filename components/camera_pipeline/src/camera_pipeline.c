#include "camera_pipeline.h"
#include "metrics.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>

static const char *TAG = "camera";

// Pinout ESP32-S3-CAM Freenove (Aithinker S3 variante WROOM).
// Confirme no datasheet da SUA placa antes de flashar.
#define PIN_PWDN     -1
#define PIN_RESET    -1
#define PIN_XCLK     15
#define PIN_SIOD     4
#define PIN_SIOC     5
#define PIN_D7       16
#define PIN_D6       17
#define PIN_D5       18
#define PIN_D4       12
#define PIN_D3       10
#define PIN_D2       8
#define PIN_D1       9
#define PIN_D0       11
#define PIN_VSYNC    6
#define PIN_HREF     7
#define PIN_PCLK     13

static _Atomic uintptr_t s_latest_fb = 0;
static TaskHandle_t s_capture_task = NULL;
static _Atomic bool s_running = false;
static _Atomic bool s_present = false;

esp_err_t camera_pipeline_init(void) {
    camera_config_t cfg = {
        .pin_pwdn       = PIN_PWDN,
        .pin_reset      = PIN_RESET,
        .pin_xclk       = PIN_XCLK,
        .pin_sccb_sda   = PIN_SIOD,
        .pin_sccb_scl   = PIN_SIOC,
        .pin_d7 = PIN_D7, .pin_d6 = PIN_D6, .pin_d5 = PIN_D5, .pin_d4 = PIN_D4,
        .pin_d3 = PIN_D3, .pin_d2 = PIN_D2, .pin_d1 = PIN_D1, .pin_d0 = PIN_D0,
        .pin_vsync      = PIN_VSYNC,
        .pin_href       = PIN_HREF,
        .pin_pclk       = PIN_PCLK,
        .xclk_freq_hz   = 20000000,
        .ledc_timer     = LEDC_TIMER_0,
        .ledc_channel   = LEDC_CHANNEL_0,
        .pixel_format   = PIXFORMAT_JPEG,
        .frame_size     = FRAMESIZE_QVGA,    // 320x240
        .jpeg_quality   = 16,                // L1
        .fb_count       = 3,                 // triple buffer
        .fb_location    = CAMERA_FB_IN_PSRAM,
        .grab_mode      = CAMERA_GRAB_LATEST,
    };

    esp_err_t err = esp_camera_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_camera_init falhou (0x%x) — seguindo SEM olhos", err);
        atomic_store(&s_present, false);
        return ESP_ERR_NOT_FOUND;
    }
    atomic_store(&s_present, true);
    ESP_LOGI(TAG, "OV2640 inicializada (QVGA JPEG, triple buffer)");
    return ESP_OK;
}

camera_fb_t *camera_pipeline_take_latest(void) {
    return (camera_fb_t *)atomic_exchange(&s_latest_fb, 0);
}

void camera_pipeline_return(camera_fb_t *fb) {
    if (fb) esp_camera_fb_return(fb);
}

void camera_pipeline_set_quality(uint8_t q) {
    sensor_t *s = esp_camera_sensor_get();
    if (s) s->set_quality(s, q);
}

static void capture_task(void *arg) {
    while (atomic_load(&s_running)) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (!fb) {
            ESP_LOGW(TAG, "esp_camera_fb_get retornou NULL");
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        metrics_inc(METRIC_CAPTURES_TOTAL);

        // Publica novo no slot atômico; se já havia um lá (TX não consumiu),
        // recolhe e devolve ao driver — drop silencioso.
        uintptr_t old = atomic_exchange(&s_latest_fb, (uintptr_t)fb);
        if (old) {
            esp_camera_fb_return((camera_fb_t *)old);
            metrics_inc(METRIC_CAPTURES_DROPPED);
        }
    }
    // Sair limpo: devolve o que ficou no slot.
    uintptr_t leftover = atomic_exchange(&s_latest_fb, 0);
    if (leftover) esp_camera_fb_return((camera_fb_t *)leftover);
    vTaskDelete(NULL);
}

esp_err_t camera_pipeline_start(void) {
    if (atomic_load(&s_running)) return ESP_OK;
    atomic_store(&s_running, true);
    BaseType_t ok = xTaskCreatePinnedToCore(
        capture_task, "cam_cap", 4096, NULL,
        configMAX_PRIORITIES - 3, &s_capture_task, 0   // Core 0
    );
    return (ok == pdPASS) ? ESP_OK : ESP_FAIL;
}

void camera_pipeline_stop(void) {
    atomic_store(&s_running, false);
    s_capture_task = NULL;   // task se autodeleta
}

bool camera_pipeline_present(void) {
    return atomic_load(&s_present);
}
