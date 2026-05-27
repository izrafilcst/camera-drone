#pragma once
#include "esp_err.h"
#include <stdint.h>

// Carrega o MAC do receptor armazenado em NVS.
// Retorna ESP_ERR_NVS_NOT_FOUND se ainda não pareado.
esp_err_t pair_store_load(uint8_t out_mac[6]);

// Grava o MAC do receptor em NVS.
esp_err_t pair_store_save(const uint8_t mac[6]);

// Apaga o pareamento (força re-pareamento no próximo boot).
esp_err_t pair_store_clear(void);
