# camera-drone — Módulo TX

Firmware ESP-IDF para o módulo **transmissor** de um robô com câmera.
Captura vídeo JPEG via OV2640 e envia os frames fragmentados por **ESP-NOW** a 24 fps para um módulo receptor com display TFT 320×240. O pareamento inicial é feito via **BLE com PIN** e o MAC do receptor fica persistido em NVS.

> Guia detalhado de cada componente: [`docs/COMPONENTS.md`](docs/COMPONENTS.md)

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
├── main/app_main.c              # Boot, fluxo de pareamento, tasks TX e métricas
├── components/
│   ├── app_state/               # Estado global atômico
│   ├── metrics/                 # Contadores fps/drops/tx_ok
│   ├── frag_codec/              # Fragmenta JPEG em pacotes ESP-NOW ≤250 B
│   ├── camera_pipeline/         # OV2640 triple buffer + GRAB_LATEST
│   ├── link_transport/          # Wi-Fi STA + ESP-NOW
│   ├── pair_store/              # Persiste MAC do RX em NVS
│   └── pairing_ble/             # NimBLE GATT server com PIN
├── host_tests/                  # Testes Unity sem placa (cmake/ctest)
├── docs/
│   ├── COMPONENTS.md            # Guia de cada componente e sua API
│   └── superpowers/{specs,plans}/   # Spec técnica + plano V0
├── platformio.ini               # N16R8: DIO flash + OPI PSRAM + /dev/ttyACM0
├── sdkconfig.defaults           # Flash 16 MB, PSRAM 80 MHz, CPU 240 MHz, NimBLE
└── partitions.csv               # 3 MB factory + 2× 3 MB OTA + NVS
```

---

## Configuração

### Antes do primeiro flash (opcional)

| Item | Onde | Default |
|---|---|---|
| PIN de pareamento | `main/app_main.c` — `PAIRING_PIN` | `1234` |
| Canal Wi-Fi (ESP-NOW) | `main/app_main.c` — `WIFI_CHANNEL` | `6` |
| Timeout BLE | `main/app_main.c` — `pairing_ble_wait` | `120000` ms (2 min) |
| Pinout câmera | `components/camera_pipeline/src/camera_pipeline.c` | Freenove S3-CAM |
| Porta serial | `platformio.ini` — `upload_port` / `monitor_port` | `/dev/ttyACM0` |

> ⚠️ TX e RX **devem usar o mesmo canal Wi-Fi** para se enxergarem via ESP-NOW.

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
RAM:   14.4% (47,196 / 327,680 B)
Flash: 23.7% (746,683 / 3,145,728 B)
```
Medido em 2026-08-22 com `pio run` (espressif32 6.x). O número varia com a versão do
ESP-IDF — trate como ordem de grandeza, não como valor a bater exatamente.

---

## Fluxo de boot

```
TX V0 boot
  │
  ├── app_state_init + metrics_init + nvs_flash_init
  │
  ├── pair_store_load() ──► MAC do RX em NVS?
  │       │
  │   ┌───┴───┐
  │   ▼       ▼
  │  SIM     NÃO
  │   │       │
  │   │       ├── LINK_PAIRING
  │   │       ├── pairing_ble_start(PIN)  → anuncia "CAM-TX"
  │   │       │
  │   │       │   RX conecta via BLE, escreve PIN (uint32 LE),
  │   │       │   depois escreve seu MAC (6 B), lê TX MAC
  │   │       │
  │   │       ├── pairing_ble_wait()      → MAC recebido
  │   │       ├── pair_store_save(mac)
  │   │       └── pairing_ble_stop()      → libera ~190 KB para Wi-Fi
  │   │
  │   └───┬───┘
  │       ▼
  ├── esp_event_loop_create_default
  ├── link_transport_init(peer_mac, channel)   ← Wi-Fi STA sem associar + ESP-NOW
  ├── camera_pipeline_init + start             ← OV2640 + capture_task no Core 0
  │
  ├── LINK_RUNNING
  ├── xTaskCreatePinnedToCore(tx_loop, Core 1)
  └── xTaskCreatePinnedToCore(metrics_loop, Core 1)
```

### Log esperado num boot bem-sucedido

```
I (...) esp_psram: Found 8MB PSRAM device         ← Octal OK
I (...) esp_psram: Speed: 80MHz
I (...) spi_flash: flash io: dio                   ← DIO obrigatório
I (...) cpu_start: cpu freq: 240000000 Hz          ← 240 MHz
I (...) main: TX V0 boot
I (...) main: Sem pareamento gravado. Iniciando BLE (PIN: 1234) ...
I (...) BLE_INIT: Bluetooth MAC: 98:a3:16:f5:2c:96
I (...) pairing_ble: Anunciando como 'CAM-TX' — PIN: 1234 — TX MAC: 98:a3:16:f5:2c:94
```

Após pareamento concluído (no boot seguinte, MAC já em NVS):

```
I (...) pair_store: MAC: aa:bb:cc:dd:ee:ff
I (...) link: link pronto canal=6 peer=aa:bb:cc:dd:ee:ff espnow_v2 rate=24M OFDM
I (...) camera: OV2640 inicializada (QVGA JPEG, triple buffer)
I (...) main: RUNNING — RX aa:bb:cc:dd:ee:ff canal 6
I (...) main: fps_enq=23.8 fps_air=23.6 captures=240 drop=1 tx_ok=239 tx_fail=0 \
               frags=10038 acked=9985 lost=53 loss=0.5%
```

**Como ler as métricas** (janela de 10 s, zerada a cada ciclo):

| Campo | Significado |
|---|---|
| `fps_enq` | Frames que o TX **produziu e enfileirou**. Mede câmera + CPU. |
| `fps_air` | Estimativa de **entrega**, escalada pela fração de fragmentos com ACK do peer. |
| `acked` / `lost` | Fragmentos confirmados / não confirmados pelo MAC, via send callback. |
| `loss` | `lost / (acked + lost)`. Acima de ~2 % o enlace está no limite — baixe a taxa PHY ou aproxime. |

> `fps_enq` alto com `fps_air` baixo = o gargalo é o **rádio**, não a câmera.
> Se `fps_air=0.0` com `frags` subindo, nenhum callback voltou — o peer não está
> respondendo (MAC errado, canal errado, ou fora de alcance).
>
> Até 2026-08-22 existia só um contador, `fps`, e ele contava **enfileiramento**.
> Não era possível distinguir "o TX produziu 24 fps" de "o RX recebeu 24 fps".
> Ver [`../docs/DIAG-video-24fps-espnow.md`](../docs/DIAG-video-24fps-espnow.md) §2.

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

Cobre `app_state`, `metrics`, `frag_codec` (componentes sem dependência de hardware).

---

## Wire protocol resumido

Cada pacote ESP-NOW (≤ 250 B):
```
[type=0x10][seq][frame_id:2][frag_idx][frag_total][jpeg_size:2][payload_len:2]
[tx_emission_ms:4]   ← apenas no frag 0
[jpeg_data: ≤236 B no frag 0, ≤240 B nos demais]
```

Header de vídeo = **8 bytes** (`payload_len` é **uint16 LE**), então `jpeg_data` começa
no offset **14** no frag 0 e **10** nos demais. Confere: `2+8+4+236 = 250` e
`2+8+240 = 250`.

> ⚠ O `RX_HANDOFF_PROMPT.md` descrevia `payload_len` como 1 byte, e o RX foi
> implementado assim — corrompendo 100 % dos bytes de todo frame. Corrigido em
> 2026-08-22. Ver [`../docs/DIAG-video-24fps-espnow.md`](../docs/DIAG-video-24fps-espnow.md) §1.

Detalhes completos em [`docs/COMPONENTS.md`](docs/COMPONENTS.md#frag_codec--fragmentação-de-jpeg-em-pacotes-esp-now).

---

## Limitações V0

- Sem criptografia ESP-NOW (PMK/LMK)
- Sem telemetria RX → TX — qualidade e fps fixos
- Sem `pair_store_clear()` exposto via comando — força-bruta é `pio run -t erase`
- `camera_pipeline_stop()` não aguarda a task encerrar (task se autodeleta)

---

## Plano 2 (próximos passos)

- `telemetry_rx`: ESP-NOW bidirecional (jitter/drop do RX)
- `adaptation`: ajusta `app_state_set_level()` dinamicamente
- `indicator`: LED RGB para estado visual do link
- Criptografia ESP-NOW (PMK + LMK por peer)
- Comando serial para `pair_store_clear()` sem reflash

---

## Referências

- Spec técnica: [`docs/superpowers/specs/2026-05-25-modulo-tx-design.md`](docs/superpowers/specs/2026-05-25-modulo-tx-design.md)
- Plano V0: [`docs/superpowers/plans/2026-05-25-tx-v0-core-pipeline.md`](docs/superpowers/plans/2026-05-25-tx-v0-core-pipeline.md)
- Guia de componentes: [`docs/COMPONENTS.md`](docs/COMPONENTS.md)
- [ESP-IDF v5 Programming Guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/)
- [esp32-camera component](https://github.com/espressif/esp32-camera)
- [NimBLE host](https://mynewt.apache.org/latest/network/index.html)
