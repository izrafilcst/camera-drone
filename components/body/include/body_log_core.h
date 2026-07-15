#pragma once
#include "control_bus.h"
#include <stdint.h>

// Mixagem diferencial pura + estado seguro. SEM dependências de ESP-IDF
// → 100% testável em host. axis[0]=throttle, axis[1]=steer (ordem = contrato).
// L = sat(throttle + steer), R = sat(throttle - steer), saturado em [-1000,1000].
void body_log_core_apply(const control_command_t *cmd);  // computa e guarda L/R
void body_log_core_safe(void);                            // estado seguro: L=R=0
void body_log_core_get(int16_t *out_l, int16_t *out_r);   // último L/R aplicado
