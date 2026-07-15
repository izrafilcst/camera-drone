#include "control_bus.h"
#include <string.h>
#include <stdatomic.h>

// Um slot por fonte. Double-buffer + índice atômico = publicação sem lock:
// o publicador escreve no buffer inativo e só então vira o índice (release);
// o leitor lê o índice (acquire) e copia o buffer apontado. SPSC por construção.
typedef struct {
    control_command_t buf[2];
    _Atomic uint8_t   active_idx;      // qual buf guarda o último valor válido
    _Atomic uint32_t  last_update_ms;  // carimbo de chegada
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
    s->buf[nxt] = *cmd;   // escreve o buffer inativo (leitor não o observa)
    atomic_store_explicit(&s->last_update_ms, now_ms, memory_order_relaxed);
    atomic_store_explicit(&s->active_idx, nxt, memory_order_release);   // publica
    atomic_store_explicit(&s->has_value, true, memory_order_relaxed);
    atomic_store_explicit(&s_active_src, cmd->src, memory_order_release);
}

bool control_bus_read_active(control_command_t *out, uint32_t now_ms, uint32_t timeout_ms) {
    control_source_id_t src = atomic_load_explicit(&s_active_src, memory_order_acquire);
    if (src <= CTRL_SRC_NONE || src >= CTRL_SRC__COUNT) return false;

    slot_t *s = &s_slots[src];
    if (!atomic_load_explicit(&s->has_value, memory_order_relaxed)) return false;

    uint32_t last = atomic_load_explicit(&s->last_update_ms, memory_order_relaxed);
    if ((now_ms - last) > timeout_ms) return false;   // stale

    uint8_t idx = atomic_load_explicit(&s->active_idx, memory_order_acquire);
    if (out) *out = s->buf[idx];
    return true;
}

control_source_id_t control_bus_active_source(void) {
    return atomic_load_explicit(&s_active_src, memory_order_acquire);
}
