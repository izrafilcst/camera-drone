# camera-drone — Módulo TX

Firmware ESP-IDF para o módulo **transmissor** de um robô com câmera.  
Captura vídeo JPEG via OV2640 e envia os frames fragmentados por **ESP-NOW** a 24 fps para um módulo receptor com display TFT 320×240.

---

## Hardware necessário

| Item | Especificação |
|---|---|
| MCU | ESP32-S3-N16R8 (16 MB Flash, 8 MB PSRAM Octal) |
| Câmera | OV2640 — pinout Freenove ESP32-S3-CAM / AI-Thinker S3 |
| Alimentação | USB-C (desenvolvimento) ou Li-Po + boost |

> **Nota de hardware:** O ESP32-S3-N16R8 usa PSRAM Octal, que compartilha os pinos D2/D3 com o modo QIO do flash. Por isso o flash obrigatoriamente roda em **DIO** — não é escolha de performance, é restrição física. Esse projeto já está configurado corretamente (`sdkconfig.defaults` + `platformio.ini`).

---

## Pré-requisitos

### Toolchain

O projeto usa **PlatformIO** como frontend. O ESP-IDF v5.x é baixado automaticamente na primeira build.

```bash
# PlatformIO CLI (se ainda não tiver):
pip install platformio

# Verificar instalação:
pio --version   # >= 6.x
```

Alternativa: instalar a extensão **PlatformIO IDE** no VS Code (funciona sem CLI).

### Testes de lógica pura (host)

Os testes unitários rodam no próprio host (sem placa) via CMake:

```bash
cmake --version   # >= 3.16
```

---

## Estrutura do projeto

```
camera-drone/
├── main/
│   └── app_main.c          # Ponto de entrada: boot, event loop, tasks TX e métricas
├── components/
│   ├── app_state/          # Estado global thread-safe (link_state, adapt_level)
│   ├── camera_pipeline/    # Captura OV2640: triple buffer + GRAB_LATEST
│   ├── frag_codec/         # Fragmentação de frames JPEG em pacotes ESP-NOW (≤250 B)
│   ├── link_transport/     # Wi-Fi STA + ESP-NOW: init, peer, envio fragmentado
│   └── metrics/            # Contadores atômicos (fps, drops, tx_ok/fail)
├── host_tests/             # Testes Unity independentes de hardware (cmake)
│   ├── test_app_state.c
│   ├── test_metrics.c
│   └── test_frag_codec.c
├── docs/
│   └── superpowers/
│       ├── specs/          # Spec técnica completa (wire protocol, APIs)
│       └── plans/          # Plano de implementação V0
├── platformio.ini          # Configuração PIO (N16R8: DIO flash, OPI PSRAM)
├── sdkconfig.defaults      # Overrides ESP-IDF (flash 16 MB, PSRAM Octal 80 MHz)
└── partitions.csv          # 3 MB factory + 2× 3 MB OTA + NVS
```

---

## Configuração antes do primeiro flash

### 1. Definir o MAC do receptor

Edite `main/app_main.c`, linha 19:

```c
// Antes (broadcast — vaza para todos no canal):
static const uint8_t PEER_MAC[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

// Depois (MAC real do módulo RX):
static const uint8_t PEER_MAC[6] = { 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF };
```

Para descobrir o MAC do RX, carregue um firmware de diagnóstico nele e leia o log de boot (`esp_read_mac()`).

### 2. Canal Wi-Fi (opcional)

O canal padrão é **6**. Para mudar, edite a constante `WIFI_CHANNEL` no mesmo arquivo. Certifique-se de que TX e RX usam o mesmo canal.

### 3. Pinout da câmera

O pinout configurado em `components/camera_pipeline/src/camera_pipeline.c` é o da **Freenove ESP32-S3-CAM** (variante AI-Thinker S3 WROOM):

| Sinal | GPIO |
|---|---|
| XCLK | 15 |
| SIOD (SDA) | 4 |
| SIOC (SCL) | 5 |
| D7–D0 | 16, 17, 18, 12, 10, 8, 9, 11 |
| VSYNC | 6 |
| HREF | 7 |
| PCLK | 13 |

Se sua placa tiver pinout diferente, ajuste as constantes `PIN_*` no topo do arquivo.

### 4. Porta serial (para flash e monitor)

Descomente e ajuste as linhas no `platformio.ini`:

```ini
upload_port = /dev/ttyUSB0
monitor_port = /dev/ttyUSB0
```

No Linux, certifique-se de que seu usuário está no grupo `dialout`:

```bash
sudo usermod -aG dialout $USER
# (faça logout e login para aplicar)
```

---

## Build

```bash
# Compilar (sem placa):
pio run

# Saída esperada:
# RAM:   14.3% (46,804 / 327,680 B)
# Flash: 23.4% (737,023 / 3,145,728 B)
```

A primeira execução baixa o ESP-IDF e o toolchain (~500 MB). Pode levar alguns minutos.

---

## Flash

```bash
# Apagar + gravar + verificar:
pio run -t erase && pio run -t upload

# Ou apenas gravar (sem apagar):
pio run -t upload
```

---

## Monitor serial

```bash
pio device monitor
```

Log esperado no boot bem-sucedido:

```
I (xxx) esp_psram: Found 8MB PSRAM device
I (xxx) esp_psram: Octal PSRAM enabled
I (xxx) main: TX V0 boot
W (xxx) main: PEER_MAC=FF:FF:FF:FF:FF:FF (broadcast) — ajuste em app_main.c
I (xxx) camera: OV2640 inicializada (QVGA JPEG, triple buffer)
I (xxx) main: RUNNING
```

A cada 10 segundos o log imprime um snapshot de métricas:

```
I (xxx) main: fps=23.8 captures=14400 drop=58 tx_ok=14342 tx_fail=0 frags=602364
```

### Verificação de PSRAM

Se o log de boot **não** mostrar `Found 8MB PSRAM device`, a câmera vai falhar ao alocar framebuffers (panic). Causas comuns:

- sdkconfig gerado com modo errado (apague `sdkconfig.esp32s3-tx` e recompile)
- Placa não é N16R8 (N8R8 tem 2 MB PSRAM Quad, não Octal — pinout diferente)

---

## Testes unitários (host)

Os testes de lógica pura (`app_state`, `metrics`, `frag_codec`) rodam sem placa:

```bash
cd host_tests
cmake -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Saída esperada:

```
Test project .../host_tests/build
    Start 1: app_state
1/3 Test #1: app_state ......................   Passed
    Start 2: metrics
2/3 Test #2: metrics ........................   Passed
    Start 3: frag_codec
3/3 Test #3: frag_codec .....................   Passed

100% tests passed, 0 tests failed
```

---

## Arquitetura de runtime

```
Core 0                          Core 1
───────────────────────         ────────────────────────────────────
capture_task                    tx_loop
  esp_camera_fb_get()             camera_pipeline_take_latest()   ← atomic_exchange
  atomic_exchange(slot, fb)       frag_codec_count()
  se slot ocupado → drop +        loop frag:
    metrics_inc(DROPPED)            frag_codec_build()
                                    esp_now_send() — fire-and-forget
                                  camera_pipeline_return(fb)
                                  metrics_inc(FRAMES_TX_OK)

                                metrics_loop (a cada 10 s)
                                  metrics_render() → ESP_LOGI
                                  metrics_reset()
```

**Decisões de design V0:**

| Ponto | Decisão |
|---|---|
| Transporte | ESP-NOW puro (sem Wi-Fi associado) — canal 6 fixo |
| Câmera | JPEG hardware OV2640, QVGA (320×240), qualidade 16, triple buffer |
| Modo de captura | `GRAB_LATEST` — descarta frames se TX não consumir a tempo |
| Fragmentação | 236 B de dados no frag 0, 240 B nos demais; máx. 64 frags/frame |
| Sincronização cross-core | `_Atomic uintptr_t` no slot de frame; sem mutex no hot path |
| Compressão | JPEG hardware do OV2640 (~10 KB/frame @ qualidade 16) |
| Pareamento | MAC hardcoded (Plano 2 introduzirá BLE + NVS) |
| Adaptação | Nível fixo L1 (Plano 2 introduzirá controle por telemetria RX) |

---

## Wire protocol (ESP-NOW)

Cada pacote ESP-NOW (≤ 250 B) tem o formato:

```
[type:1][seq:1][frame_id:2][frag_idx:1][frag_total:1][jpeg_size:2][payload_len:1]
[tx_emission_ms:4]  ← apenas no frag 0
[jpeg_data: ≤236 no frag 0, ≤240 nos demais]
```

- `type = 0x10` (MSG_VIDEO_FRAG)
- `seq` incrementa atomicamente por pacote enviado (uint8, wrap ok)
- `jpeg_size` é o tamanho total do frame; permite ao RX saber quando o frame está completo

---

## Limitações conhecidas (V0)

- **PEER_MAC broadcast**: sem MAC real do RX configurado, o vídeo é enviado para todos os dispositivos ESP-NOW no canal. Não use em produção.
- **Sem criptografia ESP-NOW**: PMK/LMK não configurados. Previsto no Plano 2.
- **Sem telemetria RX→TX**: o TX não recebe feedback do receptor. Qualidade e fps são fixos.
- **Sem pareamento automático**: MAC hardcoded no código-fonte.
- **`camera_pipeline_stop()` não aguarda fim da task**: a task de captura se autodeleta; não há join.

---

## Plano 2 (próximos passos)

- `pair_store`: armazena o MAC do RX em NVS após pareamento
- `pairing_ble`: fluxo BLE com PIN para descoberta do receptor
- `telemetry_rx`: ESP-NOW bidirecional — RX envia métricas de jitter/drop
- `adaptation`: ajusta qualidade JPEG dinamicamente (L0–L4 + PAUSED)
- `indicator`: LED RGB para estado visual do link

---

## Referências

- Spec técnica completa: [`docs/superpowers/specs/2026-05-25-modulo-tx-design.md`](docs/superpowers/specs/2026-05-25-modulo-tx-design.md)
- Plano de implementação: [`docs/superpowers/plans/2026-05-25-tx-v0-core-pipeline.md`](docs/superpowers/plans/2026-05-25-tx-v0-core-pipeline.md)
- [ESP-IDF Programming Guide](https://docs.espressif.com/projects/esp-idf/en/latest/)
- [esp32-camera component](https://github.com/espressif/esp32-camera)
- [ESP-NOW API](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/network/esp_now.html)
