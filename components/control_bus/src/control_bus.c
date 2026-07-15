#include "control_bus.h"
#include <string.h>
#include <stdatomic.h>

// Um slot por fonte. Double-buffer + índice atômico = publicação sem lock:
// o publicador escreve no buffer inativo e só então vira o índice (release);
// o leitor lê o índice (acquire) e copia o buffer apontado. SPSC por construção.
typedef struct {
    // Payload e carimbo de chegada co-localizados no mesmo buffer, para que o
    // veredito de staleness e o comando retornado venham SEMPRE do mesmo publish
    // (uma única release/acquire em active_idx sincroniza os dois).
    struct { control_command_t cmd; uint32_t ts_ms; } buf[2];
    _Atomic uint8_t   active_idx;      // qual buf guarda o último valor válido
    _Atomic bool      has_value;
} slot_t;

static slot_t s_slots[CTRL_SRC__COUNT];
static _Atomic control_source_id_t s_active_src;

void control_bus_init(void) {
    memset(s_slots, 0, sizeof(s_slots));
    atomic_store(&s_active_src, CTRL_SRC_NONE);
}

void control_bus_publish(const control_command_t *cmd, uint32_t now_ms) {
    if (!cmd) return;
    if (cmd->src <= CTRL_SRC_NONE || cmd->src >= CTRL_SRC__COUNT) return;

    slot_t *s = &s_slots[cmd->src];
    uint8_t cur = atomic_load_explicit(&s->active_idx, memory_order_relaxed);
    uint8_t nxt = cur ^ 1u;
    s->buf[nxt].cmd   = *cmd;    // escreve o buffer inativo (leitor não o observa)
    s->buf[nxt].ts_ms = now_ms;  // carimbo junto do payload — publicados juntos
    atomic_store_explicit(&s->active_idx, nxt, memory_order_release);   // publica cmd+ts
    atomic_store_explicit(&s->has_value, true, memory_order_relaxed);
    atomic_store_explicit(&s_active_src, cmd->src, memory_order_release);
}

bool control_bus_read_active(control_command_t *out, uint32_t now_ms, uint32_t timeout_ms) {
    control_source_id_t src = atomic_load_explicit(&s_active_src, memory_order_acquire);
    if (src <= CTRL_SRC_NONE || src >= CTRL_SRC__COUNT) return false;

    slot_t *s = &s_slots[src];
    if (!atomic_load_explicit(&s->has_value, memory_order_relaxed)) return false;

    // Uma única acquire em active_idx sincroniza o snapshot inteiro (cmd+ts):
    // staleness e payload retornado vêm do MESMO publish, sem race entre eles.
    uint8_t idx = atomic_load_explicit(&s->active_idx, memory_order_acquire);
    uint32_t last = s->buf[idx].ts_ms;
    if ((now_ms - last) > timeout_ms) return false;   // stale
    if (out) *out = s->buf[idx].cmd;
    return true;
}

control_source_id_t control_bus_active_source(void) {
    return atomic_load_explicit(&s_active_src, memory_order_acquire);
}
