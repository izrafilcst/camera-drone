#pragma once
#include <stdint.h>
#include <stddef.h>

typedef enum {
    METRIC_CAPTURES_TOTAL = 0,
    METRIC_CAPTURES_DROPPED,
    METRIC_FRAMES_TX_OK,        // frames cujos fragmentos foram todos ENFILEIRADOS
    METRIC_FRAMES_TX_FAIL,
    METRIC_FRAGMENTS_SENT,      // fragmentos enfileirados em esp_now_send()
    // --- entrega real, vinda do send callback do ESP-NOW ---
    // esp_now_send() é assíncrona: o retorno só diz "aceito na fila do driver".
    // A entrega no nível MAC (ACK do peer) só aparece no callback. Sem estes
    // dois contadores, nenhum número de fps consegue distinguir "o TX produziu"
    // de "o RX recebeu". Ver docs/DIAG-video-24fps-espnow.md §2.
    METRIC_FRAGMENTS_ACKED,     // callback = ESP_NOW_SEND_SUCCESS
    METRIC_FRAGMENTS_LOST,      // callback = ESP_NOW_SEND_FAIL (sem ACK do peer)
    METRIC__COUNT,
} metric_id_t;

void     metrics_init(void);
void     metrics_inc(metric_id_t id);
void     metrics_add(metric_id_t id, uint32_t delta);
uint32_t metrics_get(metric_id_t id);
void     metrics_reset(void);

// Render do snapshot em string ASCII. Retorna nº de bytes escritos
// (excluindo \0). Trunca se buf_len insuficiente. Formato:
// "fps_enq=23.8 fps_air=23.6 captures=238 drop=1 tx_ok=237 tx_fail=0
//  frags=9954 acked=9902 lost=52 loss=0.5%"
//
// fps_enq = taxa de ENFILEIRAMENTO (o que o TX produziu).
// fps_air = estimativa de entrega, escalada pela fração de fragmentos com ACK.
// Os dois juntos: se divergirem, o gargalo é o rádio, não a câmera.
int metrics_render(char *buf, size_t buf_len, float elapsed_seconds);
