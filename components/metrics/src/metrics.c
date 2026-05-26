#include "metrics.h"
#include <stdatomic.h>
#include <string.h>
#include <stdio.h>

static _Atomic uint32_t s_counters[METRIC__COUNT];

void metrics_init(void) {
    metrics_reset();
}

void metrics_inc(metric_id_t id) {
    if (id < METRIC__COUNT) {
        atomic_fetch_add(&s_counters[id], 1);
    }
}

void metrics_add(metric_id_t id, uint32_t delta) {
    if (id < METRIC__COUNT) {
        atomic_fetch_add(&s_counters[id], delta);
    }
}

uint32_t metrics_get(metric_id_t id) {
    if (id < METRIC__COUNT) {
        return atomic_load(&s_counters[id]);
    }
    return 0;
}

void metrics_reset(void) {
    for (int i = 0; i < METRIC__COUNT; i++) {
        atomic_store(&s_counters[i], 0);
    }
}

int metrics_render(char *buf, size_t buf_len, float elapsed_seconds) {
    uint32_t tx_ok = metrics_get(METRIC_FRAMES_TX_OK);
    float fps = (elapsed_seconds > 0.0f) ? (tx_ok / elapsed_seconds) : 0.0f;
    return snprintf(buf, buf_len,
        "fps=%.1f captures=%u drop=%u tx_ok=%u tx_fail=%u frags=%u",
        fps,
        (unsigned)metrics_get(METRIC_CAPTURES_TOTAL),
        (unsigned)metrics_get(METRIC_CAPTURES_DROPPED),
        (unsigned)tx_ok,
        (unsigned)metrics_get(METRIC_FRAMES_TX_FAIL),
        (unsigned)metrics_get(METRIC_FRAGMENTS_SENT)
    );
}
