#include "body.h"
#include "body_log_core.h"
#include "esp_log.h"

static const char *TAG = "body_log";

static const body_descriptor_t DESC = {
    .schema_version = BODY_DESC_SCHEMA_VERSION,
    .id             = BODY_LOG,
    .name           = "log",
    .n_axes         = 2,      // throttle + steer
    .caps           = 0,
};

static esp_err_t body_log_init(void) {
    ESP_LOGI(TAG, "init — mixagem diferencial (sem atuador fisico)");
    body_log_core_safe();
    return ESP_OK;
}

static void body_log_apply(const control_command_t *cmd) {
    body_log_core_apply(cmd);
    static uint32_t n = 0;
    if ((n++ % 25) == 0) {   // throttle de log: 1 a cada 25 aplicacoes (~0,5 s @ 50 Hz)
        int16_t l, r;
        body_log_core_get(&l, &r);
        ESP_LOGI(TAG, "src=%d L=%d R=%d", (int)cmd->src, (int)l, (int)r);
    }
}

static void body_log_safe(void) {
    body_log_core_safe();
    static uint32_t n = 0;
    if ((n++ % 25) == 0) {
        ESP_LOGW(TAG, "SAFE (L=0 R=0)");
    }
}

static const body_descriptor_t* body_log_describe(void) {
    return &DESC;
}

static const body_iface_t IFACE = {
    .init     = body_log_init,
    .apply    = body_log_apply,
    .safe     = body_log_safe,
    .describe = body_log_describe,
};

const body_iface_t* body_active(void) {
    return &IFACE;   // seleção compile-time nesta fatia (único corpo)
}
