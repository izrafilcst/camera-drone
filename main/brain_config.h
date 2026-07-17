#pragma once
// Config compile-time do módulo cérebro. Espelha o surface do Kconfig previsto
// na spec §8; enquanto há uma única fonte (BENCH) e um único corpo (BODY_LOG),
// a seleção é por #define — casa com o padrão RX_MAC_HARDCODED/PAIRING_PIN.
// Kconfig / strap de HW / NVS ficam como encaixe reservado.
#define CONTROL_PERIOD_MS    20    // período do brain_loop (~50 Hz)
#define CONTROL_TIMEOUT_MS   300   // staleness → failsafe (placeholder de bancada)
