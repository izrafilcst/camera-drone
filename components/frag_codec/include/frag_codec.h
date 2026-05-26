#pragma once
#include <stdint.h>
#include <stddef.h>

#define ESPNOW_PAYLOAD_MAX   250
#define ESNOW_HDR_BYTES      2   // type + seq
#define VIDEO_FRAG_HDR_BYTES 8   // frame_id+frag_idx+frag_total+jpeg_size+payload_len
#define FRAG0_EXTRA_BYTES    4   // tx_emission_ms só no frag 0

#define FRAG_DATA_MAX_0      (ESPNOW_PAYLOAD_MAX - ESNOW_HDR_BYTES - VIDEO_FRAG_HDR_BYTES - FRAG0_EXTRA_BYTES)  // 236
#define FRAG_DATA_MAX_N      (ESPNOW_PAYLOAD_MAX - ESNOW_HDR_BYTES - VIDEO_FRAG_HDR_BYTES)                       // 240

#define MSG_VIDEO_FRAG       0x10

// Calcula nº de fragmentos necessários para jpeg_size bytes.
// Retorna 0 se jpeg_size == 0; retorna >64 se for impossível
// fragmentar dentro do limite de 64 (caller deve rejeitar).
uint8_t frag_codec_count(size_t jpeg_size);

// Monta um único fragmento dentro de out_buf (≥250 B).
// Retorna nº de bytes escritos em out_buf (incluindo todos headers),
// ou 0 em caso de parâmetros inválidos.
size_t frag_codec_build(
    uint8_t *out_buf,
    size_t out_buf_len,
    uint16_t frame_id,
    uint8_t frag_idx,
    uint8_t frag_total,
    uint16_t jpeg_size,
    uint32_t tx_emission_ms,    // usado só se frag_idx == 0
    const uint8_t *jpeg,
    uint8_t seq                 // sequência da camada esnow
);
