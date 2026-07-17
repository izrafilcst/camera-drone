#pragma once
#include "esp_err.h"

// Fonte de bancada: um timer periódico publica setpoints roteirizados no
// control_bus (src = CTRL_SRC_BENCH). Prova o fluxo ponta-a-ponta sem 2º rádio.
// O script inclui uma fase SILENCIOSA que dispara o failsafe por staleness.
esp_err_t control_source_bench_start(void);
void      control_source_bench_stop(void);
