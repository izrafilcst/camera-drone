# TX V0 — Core Pipeline Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Subir o firmware do módulo TX no ESP32-S3-N16R8 CAM ao ponto em que ele faz boot, captura JPEG da OV2640 a 24 fps, fragmenta cada quadro em pacotes ESP-NOW e transmite continuamente para um peer hardcoded. Validação: 10 minutos de transmissão sustentada com `fps_avg ≥ 23.5` no log.

**Architecture:** Projeto ESP-IDF v5.x com `components/` separados por responsabilidade. V0 implementa: scaffolding do projeto, `app_state` (estado global atômico), `metrics` (contadores + dump periódico), `frag_codec` (lógica pura de fragmentação), `camera_pipeline` (OV2640 + triple buffer), `link_transport` (Wi-Fi STA + ESP-NOW TX-only), e `main` (bootstrap + loop de TX). Sem `pair_store`, `pairing_ble`, `adaptation`, `telemetry_rx` ou `indicator` — esses ficam para o Plano 2.

**Tech Stack:** ESP-IDF v5.2+, esp32-camera (gestor de componentes), esp_now, FreeRTOS, Unity (vendored para host tests), CMake.

**Referência:** spec em `docs/superpowers/specs/2026-05-25-modulo-tx-design.md`. Decisões §2, arquitetura §3, pipeline §4, transporte §6, código de fragmentação §7, estrutura §9.

---

## Estrutura de Arquivos (V0)

Cada arquivo abaixo é criado em alguma tarefa abaixo. Arquivos do Plano 2 não aparecem aqui.

```
camera-drone/
├── CMakeLists.txt                              # Task 1
├── sdkconfig.defaults                          # Task 1
├── partitions.csv                              # Task 1
├── main/
│   ├── CMakeLists.txt                          # Task 1
│   ├── idf_component.yml                       # Task 2
│   └── app_main.c                              # Task 1 (skeleton) + Task 12 (full)
├── components/
│   ├── app_state/
│   │   ├── CMakeLists.txt                      # Task 3
│   │   ├── include/app_state.h                 # Task 3
│   │   └── src/app_state.c                     # Task 3
│   ├── metrics/
│   │   ├── CMakeLists.txt                      # Task 4
│   │   ├── include/metrics.h                   # Task 4
│   │   └── src/metrics.c                       # Task 4 (counters) + Task 5 (dump)
│   ├── frag_codec/
│   │   ├── CMakeLists.txt                      # Task 6
│   │   ├── include/frag_codec.h                # Task 6
│   │   └── src/frag_codec.c                    # Task 6
│   ├── camera_pipeline/
│   │   ├── CMakeLists.txt                      # Task 7
│   │   ├── include/camera_pipeline.h           # Task 7
│   │   └── src/camera_pipeline.c               # Task 7 (init) + Task 8 (loop)
│   └── link_transport/
│       ├── CMakeLists.txt                      # Task 9
│       ├── include/link_transport.h            # Task 9
│       └── src/link_transport.c                # Task 9 (init) + Task 10 (send)
├── host_tests/
│   ├── CMakeLists.txt                          # Task 3
│   ├── unity/                                  # Task 3 (FetchContent baixa)
│   ├── test_app_state.c                        # Task 3
│   ├── test_metrics.c                          # Task 4 e 5
│   └── test_frag_codec.c                       # Task 6
└── docs/
    └── HARDWARE_TEST.md                        # Task 12
```

**Princípio:** cada `.c` alvo ≤300 linhas. Cada componente tem uma única responsabilidade clara (spec §9.1).

---

## Notas para o Engenheiro

1. **TDD é estrito para componentes puros** (`app_state`, `metrics`, `frag_codec`): teste falhando primeiro, implementa o mínimo, teste passa, commit. Use `host_tests/` para rodar em PC sem ESP32.
2. **Hardware-bound** (`camera_pipeline`, `link_transport`): teste de smoke é "compila, flasha, vê o log esperado". Sem CI on-target — engineer roda na bancada.
3. **Cadência de commits:** um commit por tarefa concluída, mensagem no formato `feat(<componente>): ...` ou `chore: ...` para scaffolding.
4. **Toolchain:** **PlatformIO é o caminho primário** (`platformio.ini` na raiz, env `esp32s3-tx`). Comandos: `pio run` (build), `pio run -t upload` (flash), `pio device monitor` (serial). Auto-instala ESP-IDF v5 + toolchain Xtensa no primeiro `pio run`. Alternativa: `idf.py` direto se já tiver IDF instalado — funciona igual porque PIO usa `framework = espidf` e respeita `main/` + `components/` + `partitions.csv` + `sdkconfig.defaults`. Host tests independem de ambos: `cmake`+`ctest` puros.
5. **Wi-Fi/ESP-NOW config:** canal 6, sem encriptação no V0 (PMK/LMK vem no Plano 2). Peer MAC do RX hardcoded em `main/app_main.c`.

---

### Task 1: Scaffolding do projeto ESP-IDF

**Files:**
- Create: `CMakeLists.txt`
- Create: `sdkconfig.defaults`
- Create: `partitions.csv`
- Create: `main/CMakeLists.txt`
- Create: `main/app_main.c`

- [ ] **Step 1: Criar `CMakeLists.txt` raiz**

```cmake
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(camera_drone_tx)
```

- [ ] **Step 2: Criar `sdkconfig.defaults`**

```
# PSRAM Octal 8 MB (ESP32-S3-N16R8)
CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y
CONFIG_ESPTOOLPY_FLASHMODE_QIO=y
CONFIG_SPIRAM=y
CONFIG_SPIRAM_MODE_OCT=y
CONFIG_SPIRAM_SPEED_80M=y
CONFIG_SPIRAM_USE_MALLOC=y
CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y

# Partição customizada (NVS + app + ota futuro)
CONFIG_PARTITION_TABLE_CUSTOM=y
CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"

# Logging
CONFIG_LOG_DEFAULT_LEVEL_INFO=y
CONFIG_LOG_COLORS=y

# FreeRTOS
CONFIG_FREERTOS_HZ=1000
CONFIG_FREERTOS_UNICORE=n

# Wi-Fi (sem connection manager, vamos no esp_wifi cru)
CONFIG_ESP_WIFI_NVS_ENABLED=y
CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM=10
CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM=32
CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER_NUM=32

# Performance
CONFIG_COMPILER_OPTIMIZATION_PERF=y
```

- [ ] **Step 3: Criar `partitions.csv`**

```
# Name,   Type, SubType, Offset,  Size, Flags
# Flash total: 16 MB = 0x1000000. Layout: nvs + phy + factory + 2 OTA slots.
nvs,      data, nvs,     0x9000,  0x6000,
phy_init, data, phy,     0xf000,  0x1000,
factory,  app,  factory, 0x10000, 0x300000,
ota_0,    app,  ota_0,   ,        0x300000,
ota_1,    app,  ota_1,   ,        0x300000,
```

> Sizing: 3 MB por slot é folgado para um app ESP-IDF típico (Wi-Fi+ESP-NOW+esp32-camera fica em ~1.2 MB). Soma total: ~9 MB, deixando ~7 MB livres para spiffs/littlefs futuros sem rebuild da tabela. **Versão anterior do plano tinha 6 MB por slot, o que excedia o flash de 16 MB — corrigido.**

- [ ] **Step 4: Criar `main/CMakeLists.txt`**

```cmake
idf_component_register(
    SRCS "app_main.c"
    INCLUDE_DIRS "."
)
```

- [ ] **Step 5: Criar `main/app_main.c` (skeleton)**

```c
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "boot");
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        ESP_LOGI(TAG, "tick");
    }
}
```

- [ ] **Step 6: Verificar build**

Caminho preferido (PlatformIO — auto-instala toolchain):
Run: `pio run -e esp32s3-tx`
Expected: `SUCCESS` no final, binário em `.pio/build/esp32s3-tx/firmware.bin`.

Alternativa (ESP-IDF nativo, se instalado):
Run: `idf.py set-target esp32s3 && idf.py build`
Expected: `Project build complete.`, binário em `build/camera_drone_tx.bin`.

Se nenhum dos dois estiver disponível no host de desenvolvimento agora, marque este step como SKIPPED — algum dev com PIO ou IDF poderá verificar o build depois.

- [ ] **Step 7: Commit**

```bash
git add CMakeLists.txt sdkconfig.defaults partitions.csv main/
git commit -m "chore: scaffolding inicial do projeto ESP-IDF para ESP32-S3"
```

---

### Task 2: Dependência esp32-camera

**Files:**
- Create: `main/idf_component.yml`

- [ ] **Step 1: Criar `main/idf_component.yml`**

```yaml
dependencies:
  espressif/esp32-camera: "^2.0.10"
  idf:
    version: ">=5.2"
```

- [ ] **Step 2: Resolver dependência**

Run: `idf.py reconfigure`
Expected: log mostrando download do `espressif/esp32-camera` em `managed_components/`.

- [ ] **Step 3: Verificar que o header é acessível**

Acrescente temporariamente em `main/app_main.c` no topo:

```c
#include "esp_camera.h"
```

Run: `idf.py build`
Expected: build passa. Se passar, remova o include (vai voltar na Task 7).

- [ ] **Step 4: Commit**

```bash
git add main/idf_component.yml main/app_main.c
git commit -m "chore: adiciona dependência esp32-camera"
```

---

### Task 3: Componente `app_state` (TDD host)

**Files:**
- Create: `components/app_state/CMakeLists.txt`
- Create: `components/app_state/include/app_state.h`
- Create: `components/app_state/src/app_state.c`
- Create: `host_tests/CMakeLists.txt`
- Create: `host_tests/test_app_state.c`

- [ ] **Step 1: Criar header `app_state.h`**

```c
#pragma once
#include <stdint.h>

typedef enum {
    LINK_INIT = 0,
    LINK_PAIRING,
    LINK_RUNNING,
    LINK_PAUSED,
} link_state_t;

typedef enum {
    L0 = 0,
    L1,
    L2,
    L3,
    L4,
    L_PAUSED,
} adapt_level_t;

void          app_state_init(void);
link_state_t  app_state_get_link(void);
void          app_state_set_link(link_state_t s);
adapt_level_t app_state_get_level(void);
void          app_state_set_level(adapt_level_t l);
uint8_t       app_state_get_jpeg_quality(void);
uint8_t       app_state_get_fps_target(void);
```

- [ ] **Step 2: Criar `host_tests/CMakeLists.txt`**

```cmake
cmake_minimum_required(VERSION 3.16)
project(camera_drone_host_tests C)

set(CMAKE_C_STANDARD 11)

include(FetchContent)
FetchContent_Declare(
    Unity
    GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
    GIT_TAG        v2.6.0
)
FetchContent_MakeAvailable(Unity)

enable_testing()

# app_state
add_executable(test_app_state
    test_app_state.c
    ${CMAKE_SOURCE_DIR}/../components/app_state/src/app_state.c
)
target_include_directories(test_app_state PRIVATE
    ${CMAKE_SOURCE_DIR}/../components/app_state/include
)
target_link_libraries(test_app_state PRIVATE unity)
add_test(NAME app_state COMMAND test_app_state)
```

- [ ] **Step 3: Escrever teste falho `host_tests/test_app_state.c`**

```c
#include "unity.h"
#include "app_state.h"

void setUp(void) { app_state_init(); }
void tearDown(void) {}

void test_default_link_is_init(void) {
    TEST_ASSERT_EQUAL_INT(LINK_INIT, app_state_get_link());
}

void test_set_get_link(void) {
    app_state_set_link(LINK_RUNNING);
    TEST_ASSERT_EQUAL_INT(LINK_RUNNING, app_state_get_link());
}

void test_default_level_is_L1(void) {
    TEST_ASSERT_EQUAL_INT(L1, app_state_get_level());
}

void test_set_get_level_updates_quality_and_fps(void) {
    app_state_set_level(L3);
    TEST_ASSERT_EQUAL_INT(L3, app_state_get_level());
    TEST_ASSERT_EQUAL_UINT8(32, app_state_get_jpeg_quality());
    TEST_ASSERT_EQUAL_UINT8(12, app_state_get_fps_target());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_default_link_is_init);
    RUN_TEST(test_set_get_link);
    RUN_TEST(test_default_level_is_L1);
    RUN_TEST(test_set_get_level_updates_quality_and_fps);
    return UNITY_END();
}
```

- [ ] **Step 4: Rodar teste e confirmar falha de link**

Run: `cmake -B host_tests/build -S host_tests && cmake --build host_tests/build`
Expected: erro de linker em `app_state_init`, `app_state_get_link` etc. (porque `app_state.c` ainda não existe).

- [ ] **Step 5: Criar `components/app_state/src/app_state.c` (mínimo)**

```c
#include "app_state.h"
#include <stdatomic.h>

static _Atomic link_state_t  s_link;
static _Atomic adapt_level_t s_level;

typedef struct { uint8_t quality; uint8_t fps; } level_cfg_t;
static const level_cfg_t LEVEL_CFG[] = {
    [L0]       = { 10, 24 },
    [L1]       = { 16, 24 },
    [L2]       = { 24, 24 },
    [L3]       = { 32, 12 },
    [L4]       = { 40, 6  },
    [L_PAUSED] = { 40, 0  },
};

void app_state_init(void) {
    atomic_store(&s_link, LINK_INIT);
    atomic_store(&s_level, L1);
}

link_state_t app_state_get_link(void) {
    return atomic_load(&s_link);
}

void app_state_set_link(link_state_t s) {
    atomic_store(&s_link, s);
}

adapt_level_t app_state_get_level(void) {
    return atomic_load(&s_level);
}

void app_state_set_level(adapt_level_t l) {
    atomic_store(&s_level, l);
}

uint8_t app_state_get_jpeg_quality(void) {
    return LEVEL_CFG[atomic_load(&s_level)].quality;
}

uint8_t app_state_get_fps_target(void) {
    return LEVEL_CFG[atomic_load(&s_level)].fps;
}
```

- [ ] **Step 6: Criar `components/app_state/CMakeLists.txt`**

```cmake
idf_component_register(
    SRCS "src/app_state.c"
    INCLUDE_DIRS "include"
)
```

- [ ] **Step 7: Rodar teste e confirmar passa**

Run: `cmake --build host_tests/build && ctest --test-dir host_tests/build --output-on-failure`
Expected: `100% tests passed, 0 tests failed out of 1`.

- [ ] **Step 8: Verificar build do firmware ainda passa**

Run: `idf.py build`
Expected: build passa (componente é compilado mas ainda não usado).

- [ ] **Step 9: Commit**

```bash
git add components/app_state/ host_tests/CMakeLists.txt host_tests/test_app_state.c
git commit -m "feat(app_state): estado global atômico (link + nível adaptativo)"
```

---

### Task 4: Componente `metrics` — contadores (TDD host)

**Files:**
- Create: `components/metrics/CMakeLists.txt`
- Create: `components/metrics/include/metrics.h`
- Create: `components/metrics/src/metrics.c`
- Modify: `host_tests/CMakeLists.txt`
- Create: `host_tests/test_metrics.c`

- [ ] **Step 1: Criar `components/metrics/include/metrics.h`**

```c
#pragma once
#include <stdint.h>

typedef enum {
    METRIC_CAPTURES_TOTAL = 0,
    METRIC_CAPTURES_DROPPED,
    METRIC_FRAMES_TX_OK,
    METRIC_FRAMES_TX_FAIL,
    METRIC_FRAGMENTS_SENT,
    METRIC__COUNT,
} metric_id_t;

void     metrics_init(void);
void     metrics_inc(metric_id_t id);
void     metrics_add(metric_id_t id, uint32_t delta);
uint32_t metrics_get(metric_id_t id);
void     metrics_reset(void);
```

- [ ] **Step 2: Adicionar entry no `host_tests/CMakeLists.txt`**

Append ao final:

```cmake
add_executable(test_metrics
    test_metrics.c
    ${CMAKE_SOURCE_DIR}/../components/metrics/src/metrics.c
)
target_include_directories(test_metrics PRIVATE
    ${CMAKE_SOURCE_DIR}/../components/metrics/include
)
target_link_libraries(test_metrics PRIVATE unity)
add_test(NAME metrics COMMAND test_metrics)
```

- [ ] **Step 3: Escrever teste `host_tests/test_metrics.c`**

```c
#include "unity.h"
#include "metrics.h"

void setUp(void) { metrics_init(); }
void tearDown(void) {}

void test_initial_counters_are_zero(void) {
    for (int i = 0; i < METRIC__COUNT; i++) {
        TEST_ASSERT_EQUAL_UINT32(0, metrics_get((metric_id_t)i));
    }
}

void test_inc_increments_one(void) {
    metrics_inc(METRIC_FRAMES_TX_OK);
    metrics_inc(METRIC_FRAMES_TX_OK);
    TEST_ASSERT_EQUAL_UINT32(2, metrics_get(METRIC_FRAMES_TX_OK));
}

void test_add_delta(void) {
    metrics_add(METRIC_FRAGMENTS_SENT, 42);
    metrics_add(METRIC_FRAGMENTS_SENT, 8);
    TEST_ASSERT_EQUAL_UINT32(50, metrics_get(METRIC_FRAGMENTS_SENT));
}

void test_counters_are_independent(void) {
    metrics_inc(METRIC_CAPTURES_TOTAL);
    metrics_inc(METRIC_CAPTURES_DROPPED);
    metrics_inc(METRIC_CAPTURES_DROPPED);
    TEST_ASSERT_EQUAL_UINT32(1, metrics_get(METRIC_CAPTURES_TOTAL));
    TEST_ASSERT_EQUAL_UINT32(2, metrics_get(METRIC_CAPTURES_DROPPED));
}

void test_reset_clears_all(void) {
    metrics_inc(METRIC_FRAMES_TX_OK);
    metrics_reset();
    TEST_ASSERT_EQUAL_UINT32(0, metrics_get(METRIC_FRAMES_TX_OK));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_initial_counters_are_zero);
    RUN_TEST(test_inc_increments_one);
    RUN_TEST(test_add_delta);
    RUN_TEST(test_counters_are_independent);
    RUN_TEST(test_reset_clears_all);
    return UNITY_END();
}
```

- [ ] **Step 4: Rodar teste — falha de linker esperada**

Run: `cmake --build host_tests/build && ctest --test-dir host_tests/build --output-on-failure`
Expected: erro de linker em `metrics_init`, `metrics_inc`, etc.

- [ ] **Step 5: Criar `components/metrics/src/metrics.c`**

```c
#include "metrics.h"
#include <stdatomic.h>
#include <string.h>

static _Atomic uint32_t s_counters[METRIC__COUNT];

void metrics_init(void) {
    metrics_reset();
}

void metrics_inc(metric_id_t id) {
    if (id < METRIC__COUNT) {
        atomic_fetch_add(&s_counters[id], 1);
    }
}

void metrics_add(metric_id_t id, uint32_t delta) {
    if (id < METRIC__COUNT) {
        atomic_fetch_add(&s_counters[id], delta);
    }
}

uint32_t metrics_get(metric_id_t id) {
    if (id < METRIC__COUNT) {
        return atomic_load(&s_counters[id]);
    }
    return 0;
}

void metrics_reset(void) {
    for (int i = 0; i < METRIC__COUNT; i++) {
        atomic_store(&s_counters[i], 0);
    }
}
```

- [ ] **Step 6: Criar `components/metrics/CMakeLists.txt`**

```cmake
idf_component_register(
    SRCS "src/metrics.c"
    INCLUDE_DIRS "include"
)
```

- [ ] **Step 7: Rodar testes (todos)**

Run: `cmake -B host_tests/build -S host_tests && cmake --build host_tests/build && ctest --test-dir host_tests/build --output-on-failure`
Expected: `100% tests passed, 0 tests failed out of 2`.

- [ ] **Step 8: Build firmware**

Run: `idf.py build`
Expected: passa.

- [ ] **Step 9: Commit**

```bash
git add components/metrics/ host_tests/CMakeLists.txt host_tests/test_metrics.c
git commit -m "feat(metrics): contadores atômicos por id"
```

---

### Task 5: Componente `metrics` — dump periódico

**Files:**
- Modify: `components/metrics/include/metrics.h`
- Modify: `components/metrics/src/metrics.c`
- Modify: `host_tests/test_metrics.c`

- [ ] **Step 1: Adicionar API de dump em `metrics.h`**

Acrescente ao final do header (antes do fim):

```c
// Render do snapshot em string ASCII. Retorna nº de bytes escritos
// (excluindo \0). Trunca se buf_len insuficiente. Formato:
// "fps=23.8 captures=14400 drop=58 tx_ok=14342 tx_fail=0 frags=602364"
int metrics_render(char *buf, size_t buf_len, float elapsed_seconds);
```

E inclua `<stddef.h>` no topo do header:

```c
#include <stddef.h>
```

- [ ] **Step 2: Adicionar teste `test_render_includes_all_fields` em `test_metrics.c`**

Acrescente antes do `main()` e registre no `main()`:

```c
void test_render_includes_all_fields(void) {
    metrics_add(METRIC_FRAMES_TX_OK, 240);
    metrics_add(METRIC_CAPTURES_TOTAL, 240);
    metrics_add(METRIC_CAPTURES_DROPPED, 0);
    metrics_add(METRIC_FRAMES_TX_FAIL, 0);
    metrics_add(METRIC_FRAGMENTS_SENT, 10080);

    char buf[256];
    int n = metrics_render(buf, sizeof(buf), 10.0f);

    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "fps=24.0"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "captures=240"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "tx_ok=240"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "frags=10080"));
}

void test_render_handles_zero_elapsed(void) {
    char buf[256];
    int n = metrics_render(buf, sizeof(buf), 0.0f);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "fps=0.0"));
}
```

Adicione `#include <string.h>` no topo se já não estiver.

E registre no `main()`:

```c
RUN_TEST(test_render_includes_all_fields);
RUN_TEST(test_render_handles_zero_elapsed);
```

- [ ] **Step 3: Rodar — falha esperada (`metrics_render` undefined)**

Run: `cmake --build host_tests/build && ctest --test-dir host_tests/build --output-on-failure`
Expected: erro de linker.

- [ ] **Step 4: Implementar `metrics_render` em `metrics.c`**

Adicione `#include <stdio.h>` no topo se ainda não estiver, e ao final do arquivo:

```c
int metrics_render(char *buf, size_t buf_len, float elapsed_seconds) {
    uint32_t tx_ok = metrics_get(METRIC_FRAMES_TX_OK);
    float fps = (elapsed_seconds > 0.0f) ? (tx_ok / elapsed_seconds) : 0.0f;
    return snprintf(buf, buf_len,
        "fps=%.1f captures=%u drop=%u tx_ok=%u tx_fail=%u frags=%u",
        fps,
        (unsigned)metrics_get(METRIC_CAPTURES_TOTAL),
        (unsigned)metrics_get(METRIC_CAPTURES_DROPPED),
        (unsigned)tx_ok,
        (unsigned)metrics_get(METRIC_FRAMES_TX_FAIL),
        (unsigned)metrics_get(METRIC_FRAGMENTS_SENT)
    );
}
```

- [ ] **Step 5: Rodar testes — todos passam**

Run: `cmake --build host_tests/build && ctest --test-dir host_tests/build --output-on-failure`
Expected: `100% tests passed`.

- [ ] **Step 6: Build firmware**

Run: `idf.py build`
Expected: passa.

- [ ] **Step 7: Commit**

```bash
git add components/metrics/ host_tests/test_metrics.c
git commit -m "feat(metrics): render de snapshot em ASCII para log"
```

---

### Task 6: Componente `frag_codec` — fragmentação pura (TDD host)

**Files:**
- Create: `components/frag_codec/CMakeLists.txt`
- Create: `components/frag_codec/include/frag_codec.h`
- Create: `components/frag_codec/src/frag_codec.c`
- Modify: `host_tests/CMakeLists.txt`
- Create: `host_tests/test_frag_codec.c`

Esta é a lógica que produz pacotes ESP-NOW a partir de um buffer JPEG. Spec §6.3 e §7.2.

- [ ] **Step 1: Criar `components/frag_codec/include/frag_codec.h`**

```c
#pragma once
#include <stdint.h>
#include <stddef.h>

#define ESPNOW_PAYLOAD_MAX   250
#define ESNOW_HDR_BYTES      2   // type + seq
#define VIDEO_FRAG_HDR_BYTES 8   // frame_id+frag_idx+frag_total+jpeg_size+payload_len
#define FRAG0_EXTRA_BYTES    4   // tx_emission_ms só no frag 0

#define FRAG_DATA_MAX_0      (ESPNOW_PAYLOAD_MAX - ESNOW_HDR_BYTES - VIDEO_FRAG_HDR_BYTES - FRAG0_EXTRA_BYTES)  // 236
#define FRAG_DATA_MAX_N      (ESPNOW_PAYLOAD_MAX - ESNOW_HDR_BYTES - VIDEO_FRAG_HDR_BYTES)                       // 240

#define MSG_VIDEO_FRAG       0x10

// Calcula nº de fragmentos necessários para jpeg_size bytes.
// Retorna 0 se jpeg_size == 0; retorna >64 se for impossível
// fragmentar dentro do limite de 64 (caller deve rejeitar).
uint8_t frag_codec_count(size_t jpeg_size);

// Monta um único fragmento dentro de out_buf (≥250 B).
// Retorna nº de bytes escritos em out_buf (incluindo todos headers),
// ou 0 em caso de parâmetros inválidos.
size_t frag_codec_build(
    uint8_t *out_buf,
    size_t out_buf_len,
    uint16_t frame_id,
    uint8_t frag_idx,
    uint8_t frag_total,
    uint16_t jpeg_size,
    uint32_t tx_emission_ms,    // usado só se frag_idx == 0
    const uint8_t *jpeg,
    uint8_t seq                 // sequência da camada esnow
);
```

- [ ] **Step 2: Adicionar entry no `host_tests/CMakeLists.txt`**

Append ao final:

```cmake
add_executable(test_frag_codec
    test_frag_codec.c
    ${CMAKE_SOURCE_DIR}/../components/frag_codec/src/frag_codec.c
)
target_include_directories(test_frag_codec PRIVATE
    ${CMAKE_SOURCE_DIR}/../components/frag_codec/include
)
target_link_libraries(test_frag_codec PRIVATE unity)
add_test(NAME frag_codec COMMAND test_frag_codec)
```

- [ ] **Step 3: Escrever testes em `host_tests/test_frag_codec.c`**

```c
#include "unity.h"
#include "frag_codec.h"
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

void test_count_empty(void) {
    TEST_ASSERT_EQUAL_UINT8(0, frag_codec_count(0));
}

void test_count_fits_in_first_frag(void) {
    TEST_ASSERT_EQUAL_UINT8(1, frag_codec_count(100));
    TEST_ASSERT_EQUAL_UINT8(1, frag_codec_count(FRAG_DATA_MAX_0));   // exatamente 236
}

void test_count_overflows_to_second_frag(void) {
    TEST_ASSERT_EQUAL_UINT8(2, frag_codec_count(FRAG_DATA_MAX_0 + 1));
    TEST_ASSERT_EQUAL_UINT8(2, frag_codec_count(FRAG_DATA_MAX_0 + FRAG_DATA_MAX_N));   // 236+240=476
}

void test_count_typical_l1_frame(void) {
    // 10 KB típico → 1 + ceil((10240-236)/240) = 1 + 42 = 43 fragments
    TEST_ASSERT_EQUAL_UINT8(43, frag_codec_count(10240));
}

void test_count_max_payload(void) {
    // 64 fragments suporta 236 + 63*240 = 15356 bytes
    TEST_ASSERT_EQUAL_UINT8(64, frag_codec_count(15356));
    TEST_ASSERT_TRUE(frag_codec_count(15357) > 64);   // pede rejeição
}

void test_build_frag0_layout(void) {
    uint8_t jpeg[500];
    for (int i = 0; i < 500; i++) jpeg[i] = (uint8_t)i;

    uint8_t out[ESPNOW_PAYLOAD_MAX];
    size_t n = frag_codec_build(out, sizeof(out),
        /*frame_id*/ 0x1234,
        /*frag_idx*/ 0,
        /*frag_total*/ 3,
        /*jpeg_size*/ 500,
        /*tx_emission_ms*/ 0xDEADBEEF,
        jpeg,
        /*seq*/ 7
    );

    // 2 (esnow) + 8 (frag hdr) + 4 (ts) + 236 (data) = 250
    TEST_ASSERT_EQUAL_size_t(250, n);
    TEST_ASSERT_EQUAL_HEX8(MSG_VIDEO_FRAG, out[0]);   // type
    TEST_ASSERT_EQUAL_UINT8(7, out[1]);                // seq

    // frame_id LE
    TEST_ASSERT_EQUAL_UINT8(0x34, out[2]);
    TEST_ASSERT_EQUAL_UINT8(0x12, out[3]);
    TEST_ASSERT_EQUAL_UINT8(0, out[4]);                // frag_idx
    TEST_ASSERT_EQUAL_UINT8(3, out[5]);                // frag_total

    // jpeg_size LE
    TEST_ASSERT_EQUAL_UINT8(500 & 0xFF, out[6]);
    TEST_ASSERT_EQUAL_UINT8((500 >> 8) & 0xFF, out[7]);

    // payload_len LE
    TEST_ASSERT_EQUAL_UINT8(236, out[8]);
    TEST_ASSERT_EQUAL_UINT8(0, out[9]);

    // tx_emission_ms LE em out[10..13]
    TEST_ASSERT_EQUAL_UINT8(0xEF, out[10]);
    TEST_ASSERT_EQUAL_UINT8(0xBE, out[11]);
    TEST_ASSERT_EQUAL_UINT8(0xAD, out[12]);
    TEST_ASSERT_EQUAL_UINT8(0xDE, out[13]);

    // data começa em out[14] com jpeg[0..235]
    for (int i = 0; i < 236; i++) {
        TEST_ASSERT_EQUAL_UINT8(jpeg[i], out[14 + i]);
    }
}

void test_build_frag_n_layout(void) {
    uint8_t jpeg[500];
    for (int i = 0; i < 500; i++) jpeg[i] = (uint8_t)i;

    uint8_t out[ESPNOW_PAYLOAD_MAX];
    size_t n = frag_codec_build(out, sizeof(out),
        /*frame_id*/ 0x1234,
        /*frag_idx*/ 1,
        /*frag_total*/ 3,
        /*jpeg_size*/ 500,
        /*tx_emission_ms*/ 0,
        jpeg,
        /*seq*/ 7
    );

    // 2 (esnow) + 8 (frag hdr) + 240 (data) = 250
    TEST_ASSERT_EQUAL_size_t(250, n);
    TEST_ASSERT_EQUAL_UINT8(1, out[4]);                // frag_idx
    TEST_ASSERT_EQUAL_UINT8(240, out[8]);              // payload_len (LE)
    TEST_ASSERT_EQUAL_UINT8(0, out[9]);

    // data começa em out[10] com jpeg[236..475]
    for (int i = 0; i < 240; i++) {
        TEST_ASSERT_EQUAL_UINT8(jpeg[236 + i], out[10 + i]);
    }
}

void test_build_last_partial_frag(void) {
    uint8_t jpeg[500];
    for (int i = 0; i < 500; i++) jpeg[i] = (uint8_t)i;

    // 500 - 236 - 240 = 24 bytes restantes no último frag
    uint8_t out[ESPNOW_PAYLOAD_MAX];
    size_t n = frag_codec_build(out, sizeof(out),
        0x1234, /*frag_idx*/ 2, /*frag_total*/ 3, 500, 0, jpeg, 7
    );

    TEST_ASSERT_EQUAL_size_t(2 + 8 + 24, n);           // = 34
    TEST_ASSERT_EQUAL_UINT8(2, out[4]);                // frag_idx
    TEST_ASSERT_EQUAL_UINT8(24, out[8]);               // payload_len
    TEST_ASSERT_EQUAL_UINT8(jpeg[476], out[10]);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_count_empty);
    RUN_TEST(test_count_fits_in_first_frag);
    RUN_TEST(test_count_overflows_to_second_frag);
    RUN_TEST(test_count_typical_l1_frame);
    RUN_TEST(test_count_max_payload);
    RUN_TEST(test_build_frag0_layout);
    RUN_TEST(test_build_frag_n_layout);
    RUN_TEST(test_build_last_partial_frag);
    return UNITY_END();
}
```

- [ ] **Step 4: Rodar — falha esperada**

Run: `cmake -B host_tests/build -S host_tests && cmake --build host_tests/build && ctest --test-dir host_tests/build --output-on-failure`
Expected: linker error em `frag_codec_count`/`frag_codec_build`.

- [ ] **Step 5: Implementar `components/frag_codec/src/frag_codec.c`**

```c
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
```

- [ ] **Step 6: Criar `components/frag_codec/CMakeLists.txt`**

```cmake
idf_component_register(
    SRCS "src/frag_codec.c"
    INCLUDE_DIRS "include"
)
```

- [ ] **Step 7: Rodar todos os host tests**

Run: `cmake -B host_tests/build -S host_tests && cmake --build host_tests/build && ctest --test-dir host_tests/build --output-on-failure`
Expected: `100% tests passed, 0 tests failed out of 3`.

- [ ] **Step 8: Build firmware**

Run: `idf.py build`
Expected: passa.

- [ ] **Step 9: Commit**

```bash
git add components/frag_codec/ host_tests/CMakeLists.txt host_tests/test_frag_codec.c
git commit -m "feat(frag_codec): fragmentação JPEG para ESP-NOW (lógica pura)"
```

---

### Task 7: Componente `camera_pipeline` — init OV2640

**Files:**
- Create: `components/camera_pipeline/CMakeLists.txt`
- Create: `components/camera_pipeline/include/camera_pipeline.h`
- Create: `components/camera_pipeline/src/camera_pipeline.c`

> **Nota:** os GPIOs abaixo são do **ESP32-S3-CAM padrão Freenove/Aithinker S3**. Se a placa for diferente, ajuste o pinout antes de flashar. Pinouts comuns documentados no README de `espressif/esp32-camera`.

- [ ] **Step 1: Criar `components/camera_pipeline/include/camera_pipeline.h`**

```c
#pragma once
#include "esp_err.h"
#include "esp_camera.h"

esp_err_t     camera_pipeline_init(void);
esp_err_t     camera_pipeline_start(void);
void          camera_pipeline_stop(void);
camera_fb_t * camera_pipeline_take_latest(void);
void          camera_pipeline_return(camera_fb_t *fb);
void          camera_pipeline_set_quality(uint8_t q);   // 0..63
```

- [ ] **Step 2: Criar `components/camera_pipeline/src/camera_pipeline.c` (apenas init)**

```c
#include "camera_pipeline.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>

static const char *TAG = "camera";

// Pinout ESP32-S3-CAM Freenove (Aithinker S3 variante WROOM).
// Confirme no datasheet da SUA placa antes de flashar.
#define PIN_PWDN     -1
#define PIN_RESET    -1
#define PIN_XCLK     15
#define PIN_SIOD     4
#define PIN_SIOC     5
#define PIN_D7       16
#define PIN_D6       17
#define PIN_D5       18
#define PIN_D4       12
#define PIN_D3       10
#define PIN_D2       8
#define PIN_D1       9
#define PIN_D0       11
#define PIN_VSYNC    6
#define PIN_HREF     7
#define PIN_PCLK     13

static _Atomic uintptr_t s_latest_fb = 0;
static TaskHandle_t s_capture_task = NULL;
static bool s_running = false;

esp_err_t camera_pipeline_init(void) {
    camera_config_t cfg = {
        .pin_pwdn       = PIN_PWDN,
        .pin_reset      = PIN_RESET,
        .pin_xclk       = PIN_XCLK,
        .pin_sccb_sda   = PIN_SIOD,
        .pin_sccb_scl   = PIN_SIOC,
        .pin_d7 = PIN_D7, .pin_d6 = PIN_D6, .pin_d5 = PIN_D5, .pin_d4 = PIN_D4,
        .pin_d3 = PIN_D3, .pin_d2 = PIN_D2, .pin_d1 = PIN_D1, .pin_d0 = PIN_D0,
        .pin_vsync      = PIN_VSYNC,
        .pin_href       = PIN_HREF,
        .pin_pclk       = PIN_PCLK,
        .xclk_freq_hz   = 20000000,
        .ledc_timer     = LEDC_TIMER_0,
        .ledc_channel   = LEDC_CHANNEL_0,
        .pixel_format   = PIXFORMAT_JPEG,
        .frame_size     = FRAMESIZE_QVGA,    // 320x240
        .jpeg_quality   = 16,                // L1
        .fb_count       = 3,                 // triple buffer
        .fb_location    = CAMERA_FB_IN_PSRAM,
        .grab_mode      = CAMERA_GRAB_LATEST,
    };

    esp_err_t err = esp_camera_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_camera_init falhou: 0x%x", err);
        return err;
    }
    ESP_LOGI(TAG, "OV2640 inicializada (QVGA JPEG, triple buffer)");
    return ESP_OK;
}

camera_fb_t *camera_pipeline_take_latest(void) {
    return (camera_fb_t *)atomic_exchange(&s_latest_fb, 0);
}

void camera_pipeline_return(camera_fb_t *fb) {
    if (fb) esp_camera_fb_return(fb);
}

void camera_pipeline_set_quality(uint8_t q) {
    sensor_t *s = esp_camera_sensor_get();
    if (s) s->set_quality(s, q);
}

esp_err_t camera_pipeline_start(void) {
    // Implementado na Task 8.
    return ESP_FAIL;
}

void camera_pipeline_stop(void) {
    // Implementado na Task 8.
}
```

- [ ] **Step 3: Criar `components/camera_pipeline/CMakeLists.txt`**

```cmake
idf_component_register(
    SRCS "src/camera_pipeline.c"
    INCLUDE_DIRS "include"
    REQUIRES esp32-camera esp_timer freertos
)
```

- [ ] **Step 4: Build (sem flashar ainda)**

Run: `idf.py build`
Expected: passa. Se reclamar de `esp_camera_sensor_get` etc., garantir que `espressif/esp32-camera` está resolvido (Task 2).

- [ ] **Step 5: Commit**

```bash
git add components/camera_pipeline/
git commit -m "feat(camera_pipeline): init da OV2640 com triple buffer + GRAB_LATEST"
```

---

### Task 8: `camera_pipeline` — loop de captura

**Files:**
- Modify: `components/camera_pipeline/src/camera_pipeline.c`

- [ ] **Step 1: Substituir os stubs `camera_pipeline_start`/`stop` em `camera_pipeline.c`**

Localize as duas funções stub e substitua por:

```c
#include "metrics.h"

static void capture_task(void *arg) {
    while (s_running) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (!fb) {
            ESP_LOGW(TAG, "esp_camera_fb_get retornou NULL");
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        metrics_inc(METRIC_CAPTURES_TOTAL);

        // Publica novo no slot atômico; se já havia um lá (TX não consumiu),
        // recolhe e devolve ao driver — drop silencioso.
        uintptr_t old = atomic_exchange(&s_latest_fb, (uintptr_t)fb);
        if (old) {
            esp_camera_fb_return((camera_fb_t *)old);
            metrics_inc(METRIC_CAPTURES_DROPPED);
        }
    }
    // Sair limpo: devolve o que ficou no slot.
    uintptr_t leftover = atomic_exchange(&s_latest_fb, 0);
    if (leftover) esp_camera_fb_return((camera_fb_t *)leftover);
    vTaskDelete(NULL);
}

esp_err_t camera_pipeline_start(void) {
    if (s_running) return ESP_OK;
    s_running = true;
    BaseType_t ok = xTaskCreatePinnedToCore(
        capture_task, "cam_cap", 4096, NULL,
        configMAX_PRIORITIES - 3, &s_capture_task, 0   // Core 0
    );
    return (ok == pdPASS) ? ESP_OK : ESP_FAIL;
}

void camera_pipeline_stop(void) {
    s_running = false;
    s_capture_task = NULL;   // task se autodeleta
}
```

- [ ] **Step 2: Adicionar dependência `metrics` no `CMakeLists.txt`**

Abra `components/camera_pipeline/CMakeLists.txt` e modifique:

```cmake
idf_component_register(
    SRCS "src/camera_pipeline.c"
    INCLUDE_DIRS "include"
    REQUIRES esp32-camera esp_timer freertos metrics
)
```

- [ ] **Step 3: Build**

Run: `idf.py build`
Expected: passa.

- [ ] **Step 4: Commit**

```bash
git add components/camera_pipeline/
git commit -m "feat(camera_pipeline): task de captura em Core 0 com drop silencioso"
```

---

### Task 9: Componente `link_transport` — Wi-Fi STA + ESP-NOW init

**Files:**
- Create: `components/link_transport/CMakeLists.txt`
- Create: `components/link_transport/include/link_transport.h`
- Create: `components/link_transport/src/link_transport.c`

> No V0 ainda não usamos `pair_store`. O peer MAC é passado como parâmetro pelo `main`.

- [ ] **Step 1: Criar `components/link_transport/include/link_transport.h`**

```c
#pragma once
#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>

// Inicializa Wi-Fi STA (sem associar), canal fixo, ESP-NOW, adiciona peer.
esp_err_t link_transport_init(const uint8_t peer_mac[6], uint8_t channel);

// Envia um quadro JPEG inteiro fragmentado. Bloqueia até enfileirar todos
// os fragments no driver ESP-NOW. Retorna ESP_OK se todos foram enfileirados.
esp_err_t link_transport_send_video_frame(
    uint16_t frame_id,
    const uint8_t *jpeg,
    size_t jpeg_len,
    uint32_t tx_emission_ms
);
```

- [ ] **Step 2: Criar `components/link_transport/src/link_transport.c`**

```c
#include "link_transport.h"
#include "frag_codec.h"
#include "metrics.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_now.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "link";
static uint8_t s_peer_mac[6];
static uint8_t s_seq = 0;
static volatile bool s_initialized = false;

// V0: sem on_send_cb. Contamos fragmentos no momento do enqueue em
// link_transport_send_video_frame (Task 10). O delivery real só vai
// ser observável quando o RX existir (Plano 2 / Plano 3).

esp_err_t link_transport_init(const uint8_t peer_mac[6], uint8_t channel) {
    if (s_initialized) return ESP_OK;

    // NVS é requisito para Wi-Fi
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    // Wi-Fi STA sem associar
    wifi_init_config_t wc = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wc));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE));

    // ESP-NOW
    ESP_ERROR_CHECK(esp_now_init());

    memcpy(s_peer_mac, peer_mac, 6);
    esp_now_peer_info_t peer = {
        .channel = channel,
        .ifidx   = WIFI_IF_STA,
        .encrypt = false,     // V0: sem encriptação
    };
    memcpy(peer.peer_addr, s_peer_mac, 6);
    ESP_ERROR_CHECK(esp_now_add_peer(&peer));

    ESP_LOGI(TAG, "link pronto canal=%u peer=%02x:%02x:%02x:%02x:%02x:%02x",
        channel, peer_mac[0], peer_mac[1], peer_mac[2],
        peer_mac[3], peer_mac[4], peer_mac[5]);
    s_initialized = true;
    return ESP_OK;
}

esp_err_t link_transport_send_video_frame(
    uint16_t frame_id, const uint8_t *jpeg, size_t jpeg_len, uint32_t tx_ts_ms
) {
    // Implementado na Task 10.
    (void)frame_id; (void)jpeg; (void)jpeg_len; (void)tx_ts_ms;
    return ESP_FAIL;
}
```

- [ ] **Step 3: Criar `components/link_transport/CMakeLists.txt`**

```cmake
idf_component_register(
    SRCS "src/link_transport.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_now nvs_flash frag_codec metrics
)
```

- [ ] **Step 4: Build**

Run: `idf.py build`
Expected: passa.

- [ ] **Step 5: Commit**

```bash
git add components/link_transport/
git commit -m "feat(link_transport): init Wi-Fi STA + ESP-NOW com peer hardcoded"
```

---

### Task 10: `link_transport` — send_video_frame

**Files:**
- Modify: `components/link_transport/src/link_transport.c`

- [ ] **Step 1: Substituir o stub `link_transport_send_video_frame`**

Localize a função stub e substitua por:

```c
esp_err_t link_transport_send_video_frame(
    uint16_t frame_id, const uint8_t *jpeg, size_t jpeg_len, uint32_t tx_ts_ms
) {
    if (!s_initialized) return ESP_ERR_INVALID_STATE;
    if (!jpeg || jpeg_len == 0) return ESP_ERR_INVALID_ARG;

    uint8_t frag_total = frag_codec_count(jpeg_len);
    if (frag_total == 0 || frag_total > 64) {
        ESP_LOGW(TAG, "jpeg_len=%u → frag_total=%u rejeitado", (unsigned)jpeg_len, frag_total);
        metrics_inc(METRIC_FRAMES_TX_FAIL);
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t buf[ESPNOW_PAYLOAD_MAX];
    for (uint8_t i = 0; i < frag_total; i++) {
        size_t n = frag_codec_build(
            buf, sizeof(buf),
            frame_id, i, frag_total,
            (uint16_t)jpeg_len,
            (i == 0) ? tx_ts_ms : 0,
            jpeg,
            s_seq++
        );
        if (n == 0) {
            metrics_inc(METRIC_FRAMES_TX_FAIL);
            return ESP_FAIL;
        }
        esp_err_t err = esp_now_send(s_peer_mac, buf, n);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "esp_now_send frag %u/%u falhou: 0x%x", i, frag_total, err);
            metrics_inc(METRIC_FRAMES_TX_FAIL);
            return err;
        }
        metrics_inc(METRIC_FRAGMENTS_SENT);
    }
    metrics_inc(METRIC_FRAMES_TX_OK);
    return ESP_OK;
}
```

- [ ] **Step 2: Build**

Run: `idf.py build`
Expected: passa.

- [ ] **Step 3: Commit**

```bash
git add components/link_transport/
git commit -m "feat(link_transport): send_video_frame com fragmentação via frag_codec"
```

---

### Task 11: Cabling completo em `main/app_main.c`

**Files:**
- Modify: `main/CMakeLists.txt`
- Modify: `main/app_main.c`

- [ ] **Step 1: Atualizar `main/CMakeLists.txt`**

```cmake
idf_component_register(
    SRCS "app_main.c"
    INCLUDE_DIRS "."
    REQUIRES app_state metrics camera_pipeline link_transport esp_timer
)
```

- [ ] **Step 2: Reescrever `main/app_main.c`**

```c
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_camera.h"

#include "app_state.h"
#include "metrics.h"
#include "camera_pipeline.h"
#include "link_transport.h"

static const char *TAG = "main";

// === V0: peer MAC hardcoded — ajuste antes de flashar ===
// Pegue o MAC do RX rodando lá `esp_efuse_mac_get_default()` e logando.
static const uint8_t PEER_MAC[6] = { 0x24, 0x6F, 0x28, 0x00, 0x00, 0x00 };
static const uint8_t WIFI_CHANNEL = 6;

static void tx_loop(void *arg) {
    uint16_t frame_id = 0;
    const TickType_t period = pdMS_TO_TICKS(42);   // ~24 fps
    TickType_t last_wake = xTaskGetTickCount();

    while (1) {
        camera_fb_t *fb = camera_pipeline_take_latest();
        if (fb) {
            uint32_t tx_ts = (uint32_t)(esp_timer_get_time() / 1000);
            (void)link_transport_send_video_frame(frame_id++, fb->buf, fb->len, tx_ts);
            camera_pipeline_return(fb);
        }
        vTaskDelayUntil(&last_wake, period);
    }
}

static void metrics_loop(void *arg) {
    uint64_t start_us = esp_timer_get_time();
    metrics_reset();
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        float elapsed = (esp_timer_get_time() - start_us) / 1e6f;
        char buf[256];
        metrics_render(buf, sizeof(buf), elapsed);
        ESP_LOGI("METRICS", "%s", buf);
    }
}

void app_main(void) {
    ESP_LOGI(TAG, "TX V0 boot");
    app_state_init();
    metrics_init();
    app_state_set_link(LINK_INIT);

    ESP_ERROR_CHECK(link_transport_init(PEER_MAC, WIFI_CHANNEL));
    ESP_ERROR_CHECK(camera_pipeline_init());
    ESP_ERROR_CHECK(camera_pipeline_start());

    app_state_set_link(LINK_RUNNING);
    ESP_LOGI(TAG, "RUNNING");

    xTaskCreatePinnedToCore(tx_loop,       "tx",      4096, NULL, configMAX_PRIORITIES - 4, NULL, 1);
    xTaskCreatePinnedToCore(metrics_loop,  "metrics", 3072, NULL, tskIDLE_PRIORITY + 1,     NULL, 1);
}
```

- [ ] **Step 3: Build**

Run: `idf.py build`
Expected: passa.

- [ ] **Step 4: Commit**

```bash
git add main/
git commit -m "feat(main): bootstrap TX V0 (init → capture → transmit @ 24fps)"
```

---

### Task 12: Smoke test on-target ("first light")

**Files:**
- Create: `docs/HARDWARE_TEST.md`

> Esta tarefa requer **hardware**: o ESP32-S3-CAM TX e um meio de observar (UART/monitor, e idealmente um sniffer ESP-NOW ou outro ESP32 rodando um receptor de debug). Para o V0, basta observar pelo log que o TX está enfileirando pacotes; o RX completo virá em outro plano.

- [ ] **Step 1: Conectar ESP32-S3-CAM via USB e flashar**

Run: `idf.py -p /dev/ttyUSB0 flash monitor`
(Ajuste a porta se necessário; em Windows pode ser `COM3` etc.)

Expected output no monitor (resumido):

```
I (xx) main: TX V0 boot
I (xx) link: link pronto canal=6 peer=24:6f:28:00:00:00
I (xx) camera: OV2640 inicializada (QVGA JPEG, triple buffer)
I (xx) main: RUNNING
I (10xxx) METRICS: fps=23.X captures=24X drop=X tx_ok=24X tx_fail=0 frags=10XXX
```

- [ ] **Step 2: Verificar critérios mínimos no log**

Aguarde 60 s de operação. Observe a primeira linha `METRICS` (10s) e a sexta (60s):

| Critério | Aceite |
|---|---|
| `fps` na primeira linha | entre 20.0 e 26.0 |
| `tx_fail` em todas as linhas | 0 |
| `drop` ≤ `captures/5` | (até 20% drop é OK em V0 — RX ainda nem existe pra consumir) |
| Memória livre (cheque `idf.py size` se quiser) | > 100 KB internal RAM |

Se `fps < 20`: investigar `tx_fail` (provavelmente fila ESP-NOW cheia) ou tempo de `esp_camera_fb_get` (PSRAM lento?).
Se `tx_fail > 0`: pode ser peer MAC errado (driver tenta entregar e dá timeout) — não bloqueia o V0, mas anote.

- [ ] **Step 3: Documentar procedimento em `docs/HARDWARE_TEST.md`**

```markdown
# Hardware Test — TX V0

## Pré-requisitos
- Placa ESP32-S3-CAM com OV2640 conectada via USB-C
- Toolchain ESP-IDF v5.2+ instalado
- Em `main/app_main.c`: `PEER_MAC` ajustado para o MAC do RX que você vai usar (ou um MAC fictício para o V0 — o driver não rejeita, só vai marcar `tx_fail` ao timeout)

## Procedimento
1. `idf.py set-target esp32s3` (uma vez)
2. `idf.py -p <porta> flash monitor`
3. Aguarde 60 segundos de operação
4. Verifique no log:
   - linha `RUNNING` aparece em < 2 s
   - primeira linha `METRICS` em ~10 s
   - `fps` entre 20.0 e 26.0
   - `tx_fail = 0` (se MAC do peer for válido) ou ignorar se MAC fictício

## Critério de pass
TX sustenta 24 fps de captura+enfileiramento por 10 minutos sem crash,
sem reboot do watchdog, e sem queda de fps abaixo de 20.

## Troubleshooting
- "Camera init failed" → pinout errado, conferir em `camera_pipeline.c`
- "PSRAM not detected" → verificar `sdkconfig.defaults` e marcar a flash mode QIO no
  `idf.py menuconfig` se a placa exigir DIO
- Boot loop → checar tensão (USB de boa qualidade, ≥1 A)
```

- [ ] **Step 4: Commit**

```bash
git add docs/HARDWARE_TEST.md
git commit -m "docs: procedimento de smoke test on-target para TX V0"
```

---

### Task 13: Soak test de 10 minutos

**Files:**
- Modify: `docs/HARDWARE_TEST.md`

> Esta tarefa só pode ser executada com hardware real e o engenheiro disponível para observar.

- [ ] **Step 1: Rodar TX por 10 minutos contínuos**

Run: `idf.py -p <porta> flash monitor`
Deixe rodando 10 min. Salve o log: pipe `monitor` para arquivo via `idf.py -p <porta> monitor | tee soak.log` (se sair do `idf.py monitor` for um problema, use `cat /dev/ttyUSB0` paralelo).

- [ ] **Step 2: Extrair fps de todas as linhas METRICS do log**

```bash
grep METRICS soak.log | grep -oE 'fps=[0-9]+\.[0-9]+' | sort -u
```

Calcule manualmente (ou com awk):

```bash
grep METRICS soak.log | awk -F'fps=' '{print $2}' | awk '{print $1}' \
  | awk 'BEGIN{min=999;n=0;s=0} {if($1<min)min=$1; s+=$1; n++} END{printf "min=%.1f avg=%.2f n=%d\n", min, s/n, n}'
```

- [ ] **Step 3: Verificar critérios**

| Métrica | Aceite |
|---|---|
| `fps_avg` (média das 60 linhas) | ≥ 23.5 |
| `fps_min` (menor `fps=` no log) | ≥ 20.0 |
| `tx_fail` na última linha | 0 (com peer real) |
| Crashes / reboots | 0 |
| Watchdog warnings (`task_wdt`) | 0 |

- [ ] **Step 4: Anexar resultado em `docs/HARDWARE_TEST.md`**

Acrescente seção ao final:

```markdown
## Resultado da Validação V0 (data: YYYY-MM-DD)

Hardware: ESP32-S3-CAM Freenove (rev X), OV2640.
Peer MAC: 24:6f:28:00:00:00 (placa Y) / fictício.
Duração do teste: 10 minutos.

- fps_avg: 23.XX
- fps_min: 2X.X
- tx_fail final: 0
- crashes: 0
- watchdog: 0

Pass.
```

- [ ] **Step 5: Commit**

```bash
git add docs/HARDWARE_TEST.md
git commit -m "docs: resultado do soak test de 10 min do V0"
```

---

## Fim do Plano 1

Ao completar a Task 13 com pass, o TX V0 está entregue: boota, captura e transmite a 24 fps de forma estável por 10 minutos. O receptor real ainda não existe, mas a pipeline emissora está validada.

### Próximos planos (não inclusos aqui)

1. **Plano 2 — Pairing + Adaptação + Telemetria.** Implementa `pair_store`, `pairing_ble`, `telemetry_rx`, `adaptation`, `indicator`, multiplex de receive em `link_transport`, e roda a bateria completa de critérios da §10 da spec (latência p99 < 100 ms, drop < 1%, reconexão < 2 s, soak térmico 30 min). Pré-requisito: spec do RX existir (outro brainstorm).
2. **Plano 3 — RX firmware.** Spec separada (não escrita ainda). Wire protocol já definido pela §6/§7 desta spec.
3. **Plano 4 — Hardware de bateria + monitoração ADC.** Spec de hardware separada.
