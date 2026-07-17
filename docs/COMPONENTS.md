# Guia de Componentes — Módulo Cérebro

Cada componente vive em `components/<nome>/` com `include/` e `src/`. Todos são consumidos pelo `main/app_main.c`.

O caminho de **controle** (`control_bus` → `brain_loop` → `body`) é o núcleo desta fatia; o caminho de **vídeo** (`camera_pipeline` → `link_transport`) só sobe se houver câmera. A ordem abaixo segue a sequência de chamada no boot.

---

## `control_bus` — setpoint last-value por fonte

**Header:** `control_bus.h`
**Deps:** nenhum (puro C, atômicos; tempo injetado)

### O que faz
Um **slot por fonte** guardando `{cmd, last_update_ms}`. `publish` sobrescreve o slot (last-value-wins: o valor velho **morre**, sem histórico, sem `seq`, sem fila). `read_active` devolve o setpoint da fonte ativa se **fresco**, senão `false` (→ failsafe no chamador). Concorrência SPSC (um publicador por fonte, um leitor) via double-buffer + índice atômico — sem lock.

```c
typedef enum {
    CTRL_SRC_NONE = 0, CTRL_SRC_BENCH, CTRL_SRC_ESPNOW_RX,
    CTRL_SRC_CRSF_UART, CTRL_SRC_AUTONOMY, CTRL_SRC__COUNT,
} control_source_id_t;

typedef struct {
    control_source_id_t src;   // identidade de primeira classe
    uint8_t   src_instance;
    int16_t   axis[4];         // [0]=throttle [1]=steer [2]=aux1 [3]=aux2, -1000..+1000
    uint16_t  buttons;
} control_command_t;
```

### API
```c
void                control_bus_init(void);
void                control_bus_publish(const control_command_t *cmd, uint32_t now_ms);
bool                control_bus_read_active(control_command_t *out, uint32_t now_ms, uint32_t timeout_ms);
control_source_id_t control_bus_active_source(void);
```

---

## `body` — corpo plugável (interface + `body_log`)

**Header:** `body.h` (iface, target) · `body_log_core.h` (lógica pura, host-testável)
**Deps:** `control_bus`

### O que faz
O corpo **se descreve** (`body_descriptor_t` versionado/serializável), **traduz** setpoint em atuação (`apply`) e **define o próprio estado seguro** (`safe`). `body_log` calcula mixagem diferencial `L = sat(throttle + steer)`, `R = sat(throttle − steer)` (saturado em ±1000) e emite por log UART; `safe()` → `L=R=0`. O *core* puro (`body_log_core.c`) é testado em host; o shim (`body_log.c`) faz o log via `esp_log`.

```c
#define BODY_DESC_SCHEMA_VERSION 1
typedef enum { BODY_NONE = 0, BODY_LOG, BODY_DIFF2, BODY_SERVO_PANTILT } body_id_t;

typedef struct {
    esp_err_t (*init)(void);
    void      (*apply)(const control_command_t *cmd);
    void      (*safe)(void);
    const body_descriptor_t* (*describe)(void);
} body_iface_t;

const body_iface_t* body_active(void);   // seleção compile-time nesta fatia
```

---

## `control_source_bench` — fonte de bancada roteirizada

**Header:** `control_source_bench.h`
**Deps:** `control_bus`, `esp_timer`

### O que faz
Um timer periódico (20 Hz) publica setpoints de um **script** cíclico (frente cheia → giro → ré+giro → **silêncio**). A fase silenciosa cessa as publicações e dispara o **failsafe** por staleness, tornando `safe()` observável no log sem intervenção manual.

### API
```c
esp_err_t control_source_bench_start(void);
void      control_source_bench_stop(void);
```

---

## `app_state` — estado global thread-safe

**Header:** `app_state.h`
**Deps:** nenhum (puro C, atômicos)

### O que faz
Mantém duas variáveis globais protegidas por `_Atomic`: o estado do link e o nível de adaptação.

```c
typedef enum { LINK_INIT, LINK_PAIRING, LINK_RUNNING, LINK_PAUSED } link_state_t;
typedef enum { L0, L1, L2, L3, L4, L_PAUSED } adapt_level_t;
```

| Nível | Qualidade JPEG | FPS alvo |
|---|---|---|
| L0 | 10 | 24 |
| L1 (default) | 16 | 24 |
| L2 | 22 | 18 |
| L3 | 28 | 12 |
| L4 | 35 | 8 |
| L_PAUSED | — | 0 |

### API
```c
void          app_state_init(void);
link_state_t  app_state_get_link(void);
void          app_state_set_link(link_state_t s);
adapt_level_t app_state_get_level(void);
void          app_state_set_level(adapt_level_t l);
uint8_t       app_state_get_jpeg_quality(void);   // derivado do nível
uint8_t       app_state_get_fps_target(void);     // derivado do nível
```

### Quando usar
- `set_link()` — boot transitions (`LINK_INIT` → `LINK_PAIRING` → `LINK_RUNNING`)
- `set_level()` — Plano 2: módulo `adaptation` chama ao receber telemetria do RX

---

## `metrics` — contadores atômicos sem lock

**Header:** `metrics.h`
**Deps:** nenhum

### O que faz
Tabela fixa de contadores `uint32_t` atômicos. Sem heap, sem mutex, sem alocação dinâmica.

```c
typedef enum {
    METRIC_CAPTURES_TOTAL,
    METRIC_CAPTURES_DROPPED,
    METRIC_FRAMES_TX_OK,
    METRIC_FRAMES_TX_FAIL,
    METRIC_FRAGMENTS_SENT,
    METRIC__COUNT,
} metric_id_t;
```

### API
```c
void     metrics_init(void);
void     metrics_inc(metric_id_t id);          // +1 atômico
void     metrics_add(metric_id_t id, uint32_t delta);
uint32_t metrics_get(metric_id_t id);
void     metrics_reset(void);
int      metrics_render(char *buf, size_t buf_len, float elapsed_seconds);
```

### Formato do snapshot
```
fps=23.8 captures=14400 drop=58 tx_ok=14342 tx_fail=0 frags=602364
```

`metrics_render()` retorna nº de bytes escritos (excluindo `\0`). Tarefa `metrics_loop` em `app_main.c` chama a cada 10 s e dá `reset()` em seguida.

---

## `frag_codec` — fragmentação de JPEG em pacotes ESP-NOW

**Header:** `frag_codec.h`
**Deps:** nenhum (pure logic)

### Limites do protocolo
```c
#define ESPNOW_PAYLOAD_MAX   250
#define ESPNOW_HDR_BYTES      2   // type + seq
#define VIDEO_FRAG_HDR_BYTES  8   // frame_id+frag_idx+frag_total+jpeg_size+payload_len
#define FRAG0_EXTRA_BYTES     4   // tx_emission_ms só no frag 0

#define FRAG_DATA_MAX_0       236   // bytes JPEG no frag 0
#define FRAG_DATA_MAX_N       240   // bytes JPEG nos demais
```

### API
```c
uint8_t frag_codec_count(size_t jpeg_size);   // nº de fragmentos; >64 = rejeitar
size_t  frag_codec_build(
    uint8_t *out_buf, size_t out_buf_len,
    uint16_t frame_id, uint8_t frag_idx, uint8_t frag_total,
    uint16_t jpeg_size,
    uint32_t tx_emission_ms,       // usado só se frag_idx == 0
    const uint8_t *jpeg,
    uint8_t seq                    // sequência camada esnow
);
```

### Layout do pacote
```
+---------+-------+----------+----------+------------+-----------+--------------+----------+
| type:1  | seq:1 | frame_id | frag_idx | frag_total | jpeg_size | payload_len  |  ...     |
| 0x10    |       |    :2    |    :1    |     :1     |    :2     |     :1       |          |
+---------+-------+----------+----------+------------+-----------+--------------+----------+
[se frag_idx == 0: tx_emission_ms:4]
[payload JPEG: ≤236 bytes (frag 0) / ≤240 bytes (frag N)]
```

### Contrato de segurança
O caller é responsável por garantir que `jpeg` tem pelo menos `jpeg_size` bytes válidos. Não há checagem de bounds. No V0 o único caller é `link_transport_send_video_frame()`, que recebe `jpeg_size` direto de `camera_fb_t->len` (confiável). Plano 2 deve revisitar essa API se for receber de fonte externa.

---

## `camera_pipeline` — captura OV2640 com triple buffer

**Header:** `camera_pipeline.h`
**Deps:** `esp32-camera` (managed_components)

### Configuração ativa
| Parâmetro | Valor |
|---|---|
| Sensor | OV2640 (autodetect) |
| Pixel format | JPEG (hardware do OV2640) |
| Frame size | QVGA — 320×240 |
| Qualidade JPEG inicial | 16 (nível L1) |
| `fb_count` | 3 (triple buffer) |
| `fb_location` | `CAMERA_FB_IN_PSRAM` |
| `grab_mode` | `CAMERA_GRAB_LATEST` (descarta atrasados) |
| XCLK | 20 MHz |

### Pinout (Freenove ESP32-S3-WROOM CAM)
```
XCLK=15  SIOD=4  SIOC=5
D7=16  D6=17  D5=18  D4=12  D3=10  D2=8  D1=9  D0=11
VSYNC=6  HREF=7  PCLK=13
PWDN=-1  RESET=-1
```

### Arquitetura
```
Core 0 (capture_task)              Core 1 (tx_loop)
  esp_camera_fb_get()                camera_pipeline_take_latest()
     │                                  │
     ▼                                  ▼
  atomic_exchange(slot, fb) ────────► atomic_exchange(slot, 0)
     │                                  │
  if old != NULL                        │
     return old (drop +1)               ▼
                                     processar + esp_camera_fb_return()
```

Sem mutex, sem fila — slot único `_Atomic uintptr_t` é toda a sincronização. Drops contados em `METRIC_CAPTURES_DROPPED`.

### API
```c
esp_err_t     camera_pipeline_init(void);          // NÃO-fatal: ESP_ERR_NOT_FOUND sem sensor
bool          camera_pipeline_present(void);       // true só após init OK com sensor
esp_err_t     camera_pipeline_start(void);         // cria capture_task no Core 0
void          camera_pipeline_stop(void);          // sinaliza task para sair
camera_fb_t * camera_pipeline_take_latest(void);   // NULL se nada novo
void          camera_pipeline_return(camera_fb_t *fb);
void          camera_pipeline_set_quality(uint8_t q);   // 0..63 (menor = mais qualidade)
```

---

## `link_transport` — Wi-Fi STA + ESP-NOW

**Header:** `link_transport.h`
**Deps:** `esp_wifi`, `nvs_flash`, `frag_codec`, `metrics`

### O que faz
1. Inicializa Wi-Fi em modo STA **sem associar a nenhum AP**, só para fixar o canal
2. Inicializa ESP-NOW, adiciona o `peer_mac` recebido como peer no canal informado
3. Expõe `link_transport_send_video_frame()` que fragmenta + envia tudo via `esp_now_send()`

### API
```c
esp_err_t link_transport_init(const uint8_t peer_mac[6], uint8_t channel);
esp_err_t link_transport_send_video_frame(
    uint16_t frame_id,
    const uint8_t *jpeg,
    size_t jpeg_len,
    uint32_t tx_emission_ms
);
```

### Detalhes
- **Sem ack callback** (`esp_now_register_send_cb`) — fire-and-forget V0
- **Sequência ESP-NOW** (`s_seq`) é `_Atomic uint8_t`, incrementa com `atomic_fetch_add`
- **Sem criptografia** (PMK/LMK): adicionado em Plano 2
- **NVS é centralizada em `app_main`** — esse componente não chama `nvs_flash_init()`

### Fluxo de envio
```
send_video_frame(frame_id, jpeg, len, ts)
  ├── total = frag_codec_count(len)
  │     se total > 64 → ESP_ERR_INVALID_SIZE
  ├── para cada i em [0..total):
  │     n = frag_codec_build(buf, ..., i, total, len, ts, jpeg, seq++)
  │     err = esp_now_send(peer, buf, n)
  │     metrics_inc(FRAGMENTS_SENT)
  │     se err: metrics_inc(FRAMES_TX_FAIL) e abort
  └── metrics_inc(FRAMES_TX_OK)
```

---

## `pair_store` — persistência do MAC do RX em NVS

**Header:** `pair_store.h`
**Deps:** `nvs_flash`

### O que faz
Wrapper minimal sobre NVS:
- Namespace: `"pair"`
- Chave: `"peer_mac"` (blob de 6 bytes)

### API
```c
esp_err_t pair_store_load(uint8_t out_mac[6]);   // ESP_ERR_NVS_NOT_FOUND se vazio
esp_err_t pair_store_save(const uint8_t mac[6]);
esp_err_t pair_store_clear(void);                // força re-pareamento
```

### Boot loop esperado
```c
if (pair_store_load(mac) != ESP_OK) {
    pairing_ble_start(PIN);
    pairing_ble_wait(mac, timeout);
    pair_store_save(mac);
    pairing_ble_stop();
}
link_transport_init(mac, channel);
```

### Como apagar o pareamento de fora
```bash
pio run -t erase     # apaga toda a flash (NVS junto)
```

---

## `pairing_ble` — pareamento BLE NimBLE com PIN

**Header:** `pairing_ble.h`
**Deps:** `bt` (NimBLE), `esp_hw_support`

### Fluxo
```
TX (peripheral)                        RX (central)
   │                                      │
   ├─ pairing_ble_start(PIN) ────► anuncia "CAM-TX" ◄── scan ────┤
   │                                      │
   │  ◄────── conn ────────────────────── │ ble_gap_connect()
   │                                      │
   │  ◄── write PIN (0x1235, uint32 LE) ──│ verifica PIN
   │   (pin_ok = true) ──┘                │
   │                                      │
   │  ◄── write RX_MAC (0x1236, 6 B) ─────│ envia próprio MAC
   │   pair_store_save(mac) ──┘           │
   │                                      │
   │  ── read TX_MAC (0x1237) ─────► RX salva nosso MAC ────────┤
   │                                      │
   ├─ pairing_ble_stop() — libera NimBLE  │
   │
   ▼
Wi-Fi + ESP-NOW pronto para usar
```

### Serviço GATT (custom)
| UUID | Direção | Permissões | Dados |
|---|---|---|---|
| `0x1234` (svc) | — | — | Serviço primário |
| `0x1235` (chr) | RX → TX | Write | `uint32_t` LE — PIN |
| `0x1236` (chr) | RX → TX | Write (após PIN ok) | 6 bytes — MAC do RX |
| `0x1237` (chr) | TX → RX | Read | 6 bytes — MAC do TX (lido de eFuse Wi-Fi STA) |

A escrita em `0x1236` retorna `BLE_ATT_ERR_INSUFFICIENT_AUTHEN` se o PIN não foi verificado primeiro.

### API
```c
esp_err_t pairing_ble_start(uint32_t pin);
esp_err_t pairing_ble_wait(uint8_t out_mac[6], uint32_t timeout_ms);
void      pairing_ble_stop(void);   // bloqueia até ble_host_task encerrar
```

### Detalhes de implementação
- `EventGroup` com `PAIRED_BIT` — `pairing_ble_wait()` bloqueia até bit ser setado
- `Semaphore` `s_task_done` — `pairing_ble_stop()` aguarda `nimble_port_run()` retornar antes de chamar `nimble_port_deinit()`
- Reconecta automaticamente em caso de `BLE_GAP_EVENT_DISCONNECT` se ainda não pareado
- O BLE consome ~190 KB de Flash + RAM durante o pareamento; `_stop()` libera tudo antes do Wi-Fi inicializar

### Como parear via celular (sem RX)
1. Instale **nRF Connect** (Android/iOS)
2. Faça scan → conecte em `CAM-TX`
3. No serviço custom `0x1234`:
   - Write em `0x1235`: `D2 04 00 00` (PIN 1234 em little-endian)
   - Write em `0x1236`: 6 bytes do MAC do "RX" (qualquer coisa serve para teste, ex: `AA BB CC DD EE FF`)
4. O log do TX mostra `Pareado com RX AA:BB:CC:DD:EE:FF`
5. TX desconecta BLE, salva em NVS e prossegue para Wi-Fi + ESP-NOW

---

## Como rodar o monitor serial

O `pio device monitor` precisa de um TTY interativo. Se não estiver disponível (ex: dentro de assistant CLI sem PTY), use:

```bash
# Alternativa 1: miniterm (sai com Ctrl+])
python3 -m serial.tools.miniterm /dev/ttyACM0 115200

# Alternativa 2: captura por N segundos (script)
python3 - <<'EOF'
import serial, time
s = serial.Serial("/dev/ttyACM0", 115200, timeout=1)
s.setDTR(False); time.sleep(0.1); s.setDTR(True)   # reset
time.sleep(0.3); s.reset_input_buffer()
deadline = time.time() + 10
while time.time() < deadline:
    line = s.readline()
    if line: print(line.decode(errors="replace").rstrip())
EOF
```

---

## Tabela de dependências entre componentes

```
app_main
  ├── app_state         (sem deps)
  ├── metrics           (sem deps)
  ├── pair_store        ─── nvs_flash
  ├── pairing_ble       ─── bt, esp_hw_support
  ├── link_transport    ─── esp_wifi, nvs_flash, frag_codec, metrics
  │     └── frag_codec  (sem deps)
  └── camera_pipeline   ─── esp32-camera (managed component)
```

---

## Testes unitários (host)

Componentes puramente lógicos têm cobertura via Unity em `host_tests/`:

```bash
cd host_tests
cmake -B build && cmake --build build
ctest --test-dir build --output-on-failure
```

| Suite | Componente testado | Casos |
|---|---|---|
| `test_app_state` | `app_state` | 4 |
| `test_metrics` | `metrics` | 7 |
| `test_frag_codec` | `frag_codec` | 8 |
| `test_control_bus` | `control_bus` | 5 |
| `test_body_log` | `body_log` (core) | 5 |

Componentes com dependência de hardware (`camera_pipeline`, `link_transport`, `pair_store`, `pairing_ble`) só rodam na placa.
