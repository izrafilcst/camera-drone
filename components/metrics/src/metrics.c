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
    uint32_t tx_ok  = metrics_get(METRIC_FRAMES_TX_OK);
    uint32_t sent   = metrics_get(METRIC_FRAGMENTS_SENT);
    uint32_t acked  = metrics_get(METRIC_FRAGMENTS_ACKED);
    uint32_t lost   = metrics_get(METRIC_FRAGMENTS_LOST);

    float fps_enq = (elapsed_seconds > 0.0f) ? (tx_ok / elapsed_seconds) : 0.0f;

    // Fração de fragmentos confirmados pelo MAC do peer. Denominador é
    // (acked + lost), não `sent`: no instante do render pode haver fragmentos
    // enfileirados cujo callback ainda não voltou, e usar `sent` faria a taxa
    // parecer artificialmente pior.
    uint32_t reported = acked + lost;
    float ack_ratio   = (reported > 0) ? ((float)acked / (float)reported) : 0.0f;
    float fps_air     = fps_enq * ack_ratio;
    float loss_pct    = (reported > 0) ? (100.0f * (float)lost / (float)reported) : 0.0f;

    return snprintf(buf, buf_len,
        "fps_enq=%.1f fps_air=%.1f captures=%u drop=%u tx_ok=%u tx_fail=%u "
        "frags=%u acked=%u lost=%u loss=%.1f%%",
        fps_enq, fps_air,
        (unsigned)metrics_get(METRIC_CAPTURES_TOTAL),
        (unsigned)metrics_get(METRIC_CAPTURES_DROPPED),
        (unsigned)tx_ok,
        (unsigned)metrics_get(METRIC_FRAMES_TX_FAIL),
        (unsigned)sent, (unsigned)acked, (unsigned)lost, loss_pct
    );
}
