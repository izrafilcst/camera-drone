#include "control_source_bench.h"
#include "control_bus.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <stdbool.h>
#include <stddef.h>

static const char *TAG = "src_bench";
#define BENCH_TICK_US   50000   // 50 ms → 20 Hz de publicação

// Script cíclico. publish=false → silêncio (sem publish) → o brain_loop
// detecta staleness e o corpo entra em safe(). Fases cobrem frente cheia,
// giro puro, ré+giro (negativos/saturação) e um gap de failsafe.
typedef struct { uint16_t ticks; bool publish; int16_t throttle; int16_t steer; } bench_phase_t;
static const bench_phase_t SCRIPT[] = {
    { 40, true,  1000,    0 },   // 2 s: frente cheia   → L=R=1000
    { 40, true,     0,  700 },   // 2 s: giro           → L=700  R=-700
    { 40, true,  -600, -600 },   // 2 s: ré + giro      → L=-1000 R=0 (satura)
    { 20, false,    0,    0 },   // 1 s: SILÊNCIO       → failsafe → safe()
};
#define SCRIPT_LEN (sizeof(SCRIPT) / sizeof(SCRIPT[0]))

static esp_timer_handle_t s_timer = NULL;
static size_t   s_phase = 0;
static uint16_t s_phase_tick = 0;

static void bench_cb(void *arg) {
    (void)arg;
    const bench_phase_t *p = &SCRIPT[s_phase];
    if (p->publish) {
        control_command_t cmd = {
            .src = CTRL_SRC_BENCH,
            .src_instance = 0,
            .axis = { p->throttle, p->steer, 0, 0 },
            .buttons = 0,
        };
        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000ULL);
        control_bus_publish(&cmd, now_ms);
    }
    if (++s_phase_tick >= p->ticks) {
        s_phase_tick = 0;
        s_phase = (s_phase + 1) % SCRIPT_LEN;
    }
}

esp_err_t control_source_bench_start(void) {
    const esp_timer_create_args_t args = {
        .callback = bench_cb,
        .name     = "bench",
    };
    esp_err_t err = esp_timer_create(&args, &s_timer);
    if (err != ESP_OK) return err;
    ESP_LOGI(TAG, "start — script %u fases, tick %d ms", (unsigned)SCRIPT_LEN, BENCH_TICK_US / 1000);
    return esp_timer_start_periodic(s_timer, BENCH_TICK_US);
}

void control_source_bench_stop(void) {
    if (s_timer) {
        esp_timer_stop(s_timer);
        esp_timer_delete(s_timer);
        s_timer = NULL;
    }
}
