#include "frag_codec.h"
#include <string.h>

uint8_t frag_codec_count(size_t jpeg_size) {
    if (jpeg_size == 0) return 0;
    if (jpeg_size <= FRAG_DATA_MAX_0) return 1;
    size_t remaining = jpeg_size - FRAG_DATA_MAX_0;
    size_t extra = (remaining + FRAG_DATA_MAX_N - 1) / FRAG_DATA_MAX_N;
    size_t total = 1 + extra;
    return (total > 255) ? 255 : (uint8_t)total;
}

static void write_u16_le(uint8_t *p, uint16_t v) {
    p[0] = v & 0xFF;
    p[1] = (v >> 8) & 0xFF;
}

static void write_u32_le(uint8_t *p, uint32_t v) {
    p[0] = v & 0xFF;
    p[1] = (v >> 8) & 0xFF;
    p[2] = (v >> 16) & 0xFF;
    p[3] = (v >> 24) & 0xFF;
}

size_t frag_codec_build(
    uint8_t *out_buf, size_t out_buf_len,
    uint16_t frame_id, uint8_t frag_idx, uint8_t frag_total,
    uint16_t jpeg_size, uint32_t tx_emission_ms,
    const uint8_t *jpeg, uint8_t seq
) {
    if (!out_buf || !jpeg || out_buf_len < ESPNOW_PAYLOAD_MAX) return 0;
    if (frag_idx >= frag_total) return 0;

    size_t src_off, payload_len;
    if (frag_idx == 0) {
        src_off = 0;
        payload_len = (jpeg_size <= FRAG_DATA_MAX_0) ? jpeg_size : FRAG_DATA_MAX_0;
    } else {
        src_off = FRAG_DATA_MAX_0 + (size_t)(frag_idx - 1) * FRAG_DATA_MAX_N;
        size_t remaining = (jpeg_size > src_off) ? (jpeg_size - src_off) : 0;
        payload_len = (remaining < FRAG_DATA_MAX_N) ? remaining : FRAG_DATA_MAX_N;
    }

    size_t pos = 0;
    out_buf[pos++] = MSG_VIDEO_FRAG;
    out_buf[pos++] = seq;
    write_u16_le(&out_buf[pos], frame_id);     pos += 2;
    out_buf[pos++] = frag_idx;
    out_buf[pos++] = frag_total;
    write_u16_le(&out_buf[pos], jpeg_size);    pos += 2;
    write_u16_le(&out_buf[pos], (uint16_t)payload_len); pos += 2;

    if (frag_idx == 0) {
        write_u32_le(&out_buf[pos], tx_emission_ms);
        pos += 4;
    }

    memcpy(&out_buf[pos], &jpeg[src_off], payload_len);
    pos += payload_len;
    return pos;
}
