#pragma once
#include <stdint.h>
#include <stdbool.h>

// Identidade da fonte — dado de primeira classe. A ordem/valores são contrato
// (serializados em logs e, no futuro, no wire RX↔TX). CTRL_SRC__COUNT é sentinela.
typedef enum {
    CTRL_SRC_NONE = 0,
    CTRL_SRC_BENCH,         // bancada (timer roteirizado)
    CTRL_SRC_ESPNOW_RX,     // módulo RX (futuro)
    CTRL_SRC_CRSF_UART,     // co-proc ELRS (futuro)
    CTRL_SRC_AUTONOMY,      // fonte embarcada / IA (futuro — slot reservado)
    CTRL_SRC__COUNT,        // sentinela — tamanho da tabela de slots
} control_source_id_t;

typedef struct {
    control_source_id_t src;   // QUEM publicou — identidade de primeira classe
    uint8_t   src_instance;    // instância (reservado p/ múltiplos do mesmo tipo)
    int16_t   axis[4];         // SETPOINT -1000..+1000
                               //   ORDEM É CONTRATO: [0]=throttle [1]=steer [2]=aux1 [3]=aux2
    uint16_t  buttons;         // bitmask de botões
} control_command_t;

// Zera todos os slots e a fonte ativa (CTRL_SRC_NONE).
void control_bus_init(void);

// Fonte publica seu setpoint mais recente (LAST-VALUE-WINS: substitui o anterior).
// Contrato SPSC: um publicador por fonte, um leitor (brain_loop). Sem lock.
// `now_ms` é injetado — o bus carimba a chegada. Ignora cmd->src fora de faixa.
void control_bus_publish(const control_command_t *cmd, uint32_t now_ms);

// Cérebro lê o setpoint da fonte ativa. Retorna false se STALE
// (sem setpoint dentro de timeout_ms) → dispara failsafe no chamador.
// Fresco no limite: (now_ms - last_update_ms) == timeout_ms ainda é fresco.
bool control_bus_read_active(control_command_t *out, uint32_t now_ms, uint32_t timeout_ms);

// Fonte que produziu o setpoint corrente (observabilidade/log). Mantida
// mesmo quando stale, para saber quem era o dono.
control_source_id_t control_bus_active_source(void);
