#pragma once
#include "esp_err.h"
#include <stdint.h>

// Inicializa o stack NimBLE e começa a anunciar como "CAM-TX".
// O RX deve conectar, escrever o PIN correto e depois enviar seu MAC.
esp_err_t pairing_ble_start(uint32_t pin);

// Bloqueia até o RX completar o fluxo de pareamento ou o timeout expirar.
// Em caso de sucesso, out_mac contém o MAC do receptor.
esp_err_t pairing_ble_wait(uint8_t out_mac[6], uint32_t timeout_ms);

// Encerra o BLE e libera memória para Wi-Fi + ESP-NOW.
void pairing_ble_stop(void);
