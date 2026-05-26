#pragma once
#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>

// Inicializa Wi-Fi STA (sem associar), canal fixo, ESP-NOW, adiciona peer.
esp_err_t link_transport_init(const uint8_t peer_mac[6], uint8_t channel);

// Envia um quadro JPEG inteiro fragmentado. Bloqueia até enfileirar todos
// os fragments no driver ESP-NOW. Retorna ESP_OK se todos foram enfileirados.
esp_err_t link_transport_send_video_frame(
    uint16_t frame_id,
    const uint8_t *jpeg,
    size_t jpeg_len,
    uint32_t tx_emission_ms
);
