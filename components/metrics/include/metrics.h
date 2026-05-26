#pragma once
#include <stdint.h>
#include <stddef.h>

typedef enum {
    METRIC_CAPTURES_TOTAL = 0,
    METRIC_CAPTURES_DROPPED,
    METRIC_FRAMES_TX_OK,
    METRIC_FRAMES_TX_FAIL,
    METRIC_FRAGMENTS_SENT,
    METRIC__COUNT,
} metric_id_t;

void     metrics_init(void);
void     metrics_inc(metric_id_t id);
void     metrics_add(metric_id_t id, uint32_t delta);
uint32_t metrics_get(metric_id_t id);
void     metrics_reset(void);

// Render do snapshot em string ASCII. Retorna nº de bytes escritos
// (excluindo \0). Trunca se buf_len insuficiente. Formato:
// "fps=23.8 captures=14400 drop=58 tx_ok=14342 tx_fail=0 frags=602364"
int metrics_render(char *buf, size_t buf_len, float elapsed_seconds);
