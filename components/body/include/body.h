#pragma once
#include "control_bus.h"
#include "esp_err.h"

#define BODY_DESC_SCHEMA_VERSION 1

typedef enum { BODY_NONE = 0, BODY_LOG, BODY_DIFF2, BODY_SERVO_PANTILT } body_id_t;

typedef struct {
    uint8_t     schema_version;   // BODY_DESC_SCHEMA_VERSION — versionado p/ evolução
    body_id_t   id;
    const char *name;
    uint8_t     n_axes;           // quantos eixos o corpo consome
    uint16_t    caps;             // bitmask RESERVADO — definido quando 2º corpo existir
} body_descriptor_t;              // layout estável/serializável (RX auto-config futuro)

typedef struct {
    esp_err_t (*init)(void);
    void      (*apply)(const control_command_t *cmd);  // aplica setpoint fresco
    void      (*safe)(void);                            // ESTADO SEGURO definido pelo corpo
    const body_descriptor_t* (*describe)(void);          // identidade + capacidades
} body_iface_t;

// Corpo ativo — seleção compile-time (único corpo nesta fatia).
// Encaixe futuro: body_probe() lê assinatura de HW.
const body_iface_t* body_active(void);
