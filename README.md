# camera-drone — Módulo Cérebro (cérebro + olhos + corpo)

Firmware ESP-IDF para um **módulo cérebro reutilizável**: recebe **comandos de controle** (setpoints com identidade de fonte), aciona um **corpo** plugável (atuadores) e — quando há câmera — transmite **vídeo** JPEG por **ESP-NOW**.

O núcleo é agnóstico ao **mecanismo** (qual rádio, qual atuador) mas ciente da **identidade** (qual fonte publicou, qual corpo está plugado). O `control_bus` guarda o **setpoint mais recente por fonte** (last-value-wins); o `brain_loop` aplica no corpo ou entra em **failsafe** por staleness. Câmera é opcional — o firmware sobe e opera controle sem sensor.

Nesta fatia há uma única fonte de bancada (`control_source_bench`) e um corpo de log (`body_log`); ESP-NOW de controle (RX→TX), co-processador RC (CRSF/ELRS) e vídeo de longo alcance são fatias seguintes.

> Guia detalhado de cada componente: [`docs/COMPONENTS.md`](docs/COMPONENTS.md)
> Spec: [`docs/superpowers/specs/2026-07-14-modulo-cerebro-design.md`](docs/superpowers/specs/2026-07-14-modulo-cerebro-design.md)

---

## Hardware

| Item | Especificação |
|---|---|
| MCU | ESP32-S3-N16R8 (16 MB Flash, 8 MB PSRAM Octal) |
| Câmera | OV2640 — pinout **Freenove ESP32-S3-WROOM CAM** |
| Alimentação | USB-C (desenvolvimento) ou Li-Po + boost |
| Porta serial | USB-OTG nativo do S3 → aparece como `/dev/ttyACM0` |

> **Nota:** O ESP32-S3-N16R8 usa PSRAM Octal, que compartilha os pinos D2/D3 com o modo QIO do flash. Por isso o flash obrigatoriamente roda em **DIO** — não é escolha de performance, é restrição física. Já configurado em `sdkconfig.defaults` + `platformio.ini`.

---

## Pré-requisitos

```bash
pip install platformio        # CLI; o ESP-IDF v5.x baixa sozinho na 1ª build
cmake --version               # ≥ 3.16 (apenas para testes host)
```

Linux — adicione seu usuário ao grupo `dialout`:
```bash
sudo usermod -aG dialout $USER     # logout/login para aplicar
```

---

## Estrutura

```
camera-drone/
├── main/
│   ├── app_main.c              # Boot: corpo → câmera opcional → bench → brain_loop
│   └── brain_config.h          # Config compile-time (período, timeout de failsafe)
├── components/
│   ├── control_bus/            # Setpoint last-value por fonte (núcleo puro)
│   ├── body/                   # Interface de corpo + body_log (mixagem + safe)
│   ├── control_source_bench/   # Fonte de bancada roteirizada (timer)
│   ├── app_state/              # Estado global atômico
│   ├── metrics/                # Contadores fps/drops/tx_ok
│   ├── frag_codec/             # Fragmenta JPEG em pacotes ESP-NOW ≤250 B
│   ├── camera_pipeline/        # OV2640 opcional (triple buffer + GRAB_LATEST)
│   ├── link_transport/         # Wi-Fi STA + ESP-NOW (path de vídeo)
│   ├── pair_store/             # Persiste MAC do RX em NVS
│   └── pairing_ble/            # NimBLE GATT server com PIN (ocioso nesta fatia)
├── host_tests/                 # Testes Unity sem placa (cmake/ctest)
├── docs/
│   ├── COMPONENTS.md           # Guia de cada componente e sua API
│   └── superpowers/{specs,plans}/   # Specs técnicas + planos
├── platformio.ini              # N16R8: DIO flash + OPI PSRAM + /dev/ttyACM0
├── sdkconfig.defaults          # Flash 16 MB, PSRAM 80 MHz, CPU 240 MHz, NimBLE
└── partitions.csv              # 3 MB factory + 2× 3 MB OTA + NVS
```

---

## Configuração

### Antes do primeiro flash (opcional)

| Item | Onde | Default |
|---|---|---|
| Período do `brain_loop` | `main/brain_config.h` — `CONTROL_PERIOD_MS` | `20` ms (~50 Hz) |
| Timeout de failsafe (staleness) | `main/brain_config.h` — `CONTROL_TIMEOUT_MS` | `300` ms |
| MAC do RX hardcoded (vídeo/bancada) | `main/app_main.c` — `RX_MAC_HARDCODED` | definido → pula BLE |
| PIN de pareamento (vídeo) | `main/app_main.c` — `PAIRING_PIN` | `1234` |
| Canal Wi-Fi / ESP-NOW (vídeo) | `main/app_main.c` — `WIFI_CHANNEL` | `6` |
| Timeout BLE (vídeo) | `main/app_main.c` — `pairing_ble_wait` | `120000` ms (2 min) |
| Pinout câmera | `components/camera_pipeline/src/camera_pipeline.c` | Freenove S3-CAM |
| Porta serial | `platformio.ini` — `upload_port` / `monitor_port` | `/dev/ttyACM0` |

> Os dois primeiros itens governam o **cérebro** (controle). Os demais só afetam o
> **path de vídeo** (olhos) — ignorados quando não há câmera.
>
> ⚠️ Para o vídeo, TX e RX **devem usar o mesmo canal Wi-Fi** para se enxergarem via ESP-NOW.

---

## Build / Flash / Monitor

```bash
pio run                      # compilar
pio run -t upload            # gravar
pio device monitor           # monitor interativo (precisa TTY)

# Alternativa de monitor (sem PTY):
python3 -m serial.tools.miniterm /dev/ttyACM0 115200
```

Para **apagar tudo** (incluindo NVS — força re-pareamento):
```bash
pio run -t erase
```

### Tamanho esperado
```
RAM:   14.9% (48,936 / 327,680 B)
Flash: 29.5% (929,499 / 3,145,728 B)
```

---

## Fluxo de boot

```
Modulo Cerebro boot
  │
  ├── app_state_init + metrics_init + control_bus_init + nvs_flash_init
  │
  ├── body = body_active();  body->init()          ← body_log (mixagem + safe)
  │
  ├── camera_pipeline_init()  (NÃO-fatal)
  │       ├── presente  → video_bringup() (pareamento/hardcoded → link → tx_loop)
  │       └── ausente   → LOGW "sem olhos", segue só com controle
  │
  ├── control_source_bench_start()                 ← timer publica setpoints
  ├── LINK_RUNNING
  └── xTaskCreatePinnedToCore(brain_loop, Core 1)  ← lê bus, aplica/failsafe @ 50 Hz
```

O `brain_loop` (período `CONTROL_PERIOD_MS`, ~20 ms):
- `control_bus_read_active()` fresco → `body->apply(cmd)` (loga `src=… L=… R=…`)
- stale (> `CONTROL_TIMEOUT_MS`) → `body->safe()` (loga `SAFE`)

### Log esperado num boot bem-sucedido (sem câmera, fonte de bancada)

```
I (...) esp_psram: Found 8MB PSRAM device         ← Octal OK
I (...) esp_psram: Speed: 80MHz
I (...) spi_flash: flash io: dio                   ← DIO obrigatório
I (...) cpu_start: cpu freq: 240000000 Hz          ← 240 MHz
I (...) main: Modulo Cerebro boot
I (...) body_log: init — mixagem diferencial (sem atuador fisico)
I (...) main: corpo: log (schema v1, 2 eixos)
W (...) camera: esp_camera_init falhou (0x...) — seguindo SEM olhos
W (...) main: sem olhos — operando so com controle
I (...) src_bench: start — script 4 fases, tick 50 ms
I (...) main: RUNNING — cerebro ativo (fonte=bench, corpo=log)
```

Com a câmera conectada, no lugar dos dois `W` sobem os olhos (`main: olhos ON — video path ativo`) e o caminho de vídeo (pareamento/MAC hardcoded → `link_transport` → `tx_loop`).

Setpoints da bancada chegando ao corpo, e o failsafe na fase silenciosa do script:

```
I (...) body_log: src=1 L=1000 R=1000        ← frente cheia (src=1 = BENCH)
I (...) body_log: src=1 L=700 R=-700         ← giro
I (...) body_log: src=1 L=-1000 R=0          ← ré+giro (satura)
W (...) body_log: SAFE (L=0 R=0)             ← fase silenciosa > 300 ms → failsafe
```

---

## Pareamento — como executar

### Cenário 1: já tenho o módulo RX com firmware
Plug RX → ele faz scan → conecta no `CAM-TX` → escreve PIN → escreve MAC. TX salva e prossegue automaticamente.

### Cenário 2: ainda não tenho o RX (validar fluxo TX isoladamente)
Use **nRF Connect** no celular:
1. Scan → conecte em `CAM-TX`
2. Serviço `0x1234` → characteristic `0x1235`: write `D2 04 00 00` (PIN 1234 LE)
3. Characteristic `0x1236`: write 6 bytes de MAC (qualquer coisa para teste, ex: `AA BB CC DD EE FF`)
4. TX salva, BLE desliga, pipeline de câmera começa

Para forçar re-pareamento: `pio run -t erase` (apaga NVS junto).

---

## Testes host

```bash
cd host_tests
cmake -B build && cmake --build build
ctest --test-dir build --output-on-failure
```

Cobre `app_state`, `metrics`, `frag_codec`, `control_bus` (last-value + staleness) e `body_log` (mixagem diferencial + estado seguro) — todos sem dependência de hardware, com tempo injetado.

---

## Wire protocol resumido

Cada pacote ESP-NOW (≤ 250 B):
```
[type=0x10][seq][frame_id:2][frag_idx][frag_total][jpeg_size:2][payload_len]
[tx_emission_ms:4]   ← apenas no frag 0
[jpeg_data: ≤236 B no frag 0, ≤240 B nos demais]
```

Detalhes completos em [`docs/COMPONENTS.md`](docs/COMPONENTS.md#frag_codec--fragmentação-de-jpeg-em-pacotes-esp-now).

---

## Limitações (fatia atual)

Controle (cérebro):
- **Fonte única** de bancada (`control_source_bench`) — sem arbitragem/prioridade/failover entre fontes
- `body_log` apenas **loga** L/R (sem atuador físico); sem `body_probe`/detecção de HW
- Failsafe é por **staleness** com timeout de bancada (`CONTROL_TIMEOUT_MS`); sem LQ/failsafe nativo de rádio

Vídeo (olhos), quando presente:
- Sem criptografia ESP-NOW (PMK/LMK)
- Sem telemetria RX → TX — qualidade e fps fixos
- Sem `pair_store_clear()` exposto via comando — força-bruta é `pio run -t erase`
- `camera_pipeline_stop()` não aguarda a task encerrar (task se autodeleta)

---

## Fatias seguintes (previstas na arquitetura)

Do design §12 — cada uma habilita a próxima:

1. `control_source_espnow` — caminho reverso RX→TX: **segunda fonte real** de controle
2. Arbitragem / prioridade / failover entre fontes (com o que testar, dado o item 1)
3. `control_source_uart` (CRSF) + receptor ExpressLRS — longo alcance, failsafe/LQ nativos
4. `body_diff2` e demais corpos reais + `body_probe` (detecção por assinatura de HW)
5. Fonte de autonomia (`CTRL_SRC_AUTONOMY`) com override humano de maior prioridade
6. Log de replay/event-stream (caixa-preta + dataset), separado do caminho de controle
7. Backend de vídeo de longo alcance + auto-config da UI do RX via `body_descriptor` serializado

> Detalhes e justificativas: design §12 e §9 (realidade de longo alcance).

---

## Referências

- Spec do cérebro: [`docs/superpowers/specs/2026-07-14-modulo-cerebro-design.md`](docs/superpowers/specs/2026-07-14-modulo-cerebro-design.md)
- Plano do cérebro: [`docs/superpowers/plans/2026-07-14-modulo-cerebro.md`](docs/superpowers/plans/2026-07-14-modulo-cerebro.md)
- ADR-001 (config compile-time em vez de Kconfig): [`docs/adr/ADR-001-config-compile-time-define-em-vez-de-kconfig.md`](docs/adr/ADR-001-config-compile-time-define-em-vez-de-kconfig.md)
- Guia de componentes: [`docs/COMPONENTS.md`](docs/COMPONENTS.md)
- Fatia TX anterior (vídeo): [`specs/2026-05-25-modulo-tx-design.md`](docs/superpowers/specs/2026-05-25-modulo-tx-design.md) · [`plans/2026-05-25-tx-v0-core-pipeline.md`](docs/superpowers/plans/2026-05-25-tx-v0-core-pipeline.md)
- [ESP-IDF v5 Programming Guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/)
- [esp32-camera component](https://github.com/espressif/esp32-camera)
- [NimBLE host](https://mynewt.apache.org/latest/network/index.html)
