# Design — Módulo Transmissor (ESP32-S3-N16R8 CAM)

**Data:** 2026-05-25
**Escopo:** firmware do TX (módulo embarcado no robô que captura vídeo via OV2640 e transmite a 24 fps para um receptor ESP32).
**Fora de escopo:** firmware do RX (display TFT, decodificação JPEG, render, input do joystick) — terá spec própria.

---

## 1. Contexto

Decisão é deste documento, premissas vêm do `CLAUDE.md` da raiz. O TX entrega vídeo 320×240 a 24 fps com latência <100 ms p95, drop <1%, reconexão <2 s e operação contínua de 30 min sem throttling.

A sessão de brainstorm fechou onze decisões antes pendentes; este documento consolida o design resultante e serve de base para o plano de implementação.

## 2. Decisões Travadas

| # | Decisão | Escolha |
|---|---|---|
| 1 | Receptor | Outro ESP32 / ESP32-S3 |
| 2 | Câmera | OV2640 (já em mãos) |
| 3 | Ambiente alvo | Variável → projetar para indoor médio (1-2 paredes, 2.4 GHz congestionado) |
| 4 | Compressão | JPEG por hardware do sensor + quantizer ajustável em runtime |
| 5 | Transporte | **Pure ESP-NOW**, multiplexado por `msg_type`. Wi-Fi STA sem associação, canal 6 fixo. Sem UDP, sem SoftAP, sem IP |
| 6 | Buffering / captura | Triple buffer em PSRAM + `CAMERA_GRAB_LATEST` |
| 7 | Recuperação | Header `{frame_id, frag_idx, frag_total, jpeg_size, payload_len}` + skip-drop, timeout 30 ms, sem FEC/ACK no path do vídeo |
| 8 | Fallback degradado | Escada: quantizer → fps (24→12→6) → pausa, recuperação no caminho inverso com histerese |
| 9 | Pareamento | BLE com PIN de 6 dígitos na 1ª conexão; MAC + PMK/LMK salvos em NVS; ESP-NOW encriptado depois |
| 10 | Telemetria de volta | ESP-NOW `MSG_TELEMETRY` a cada 500 ms (frames OK, descartados, RSSI, latência estimada) |
| 11 | Alimentação | USB-C agora; bateria Li-Po é follow-up posterior (firmware não muda materialmente) |

## 3. Arquitetura Macro

Três tarefas FreeRTOS distribuídas pelos dois cores:

```
┌─────────────────────────────────────────────────────────────────────┐
│  Core 0                              Core 1                         │
│  ┌───────────────────┐               ┌────────────────────────────┐ │
│  │ Task: Capture     │               │ Task: TX (ESP-NOW vídeo)   │ │
│  │  - drena DMA da   │  ptr atômico  │  - fragmenta JPEG          │ │
│  │    OV2640 (JPEG)  │ ────────────► │  - emite via ESP-NOW       │ │
│  │  - rotativa entre │  triple buf   │  - aplica quantizer/fps    │ │
│  │    3 framebuffers │               │    correntes               │ │
│  │  - GRAB_LATEST    │               └────────────────────────────┘ │
│  └───────────────────┘               ┌────────────────────────────┐ │
│                                      │ Task: Control              │ │
│                                      │  - recebe MSG_TELEMETRY    │ │
│                                      │  - recebe MSG_JOYSTICK     │ │
│                                      │  - decide escada fallback  │ │
│                                      └────────────────────────────┘ │
└─────────────────────────────────────────────────────────────────────┘

Estado compartilhado (atomic):
  - quantizer_atual (5..63)
  - fps_alvo (24/12/6/0)
  - link_state (INIT / PAIRING / RUNNING / PAUSED)
  - level_atual (L0..L4 / PAUSED)
```

Princípios:
- Captura nunca bloqueia na TX; se TX atrasa, framebuffer mais antigo é sobrescrito (drop silencioso).
- TX lê um ponteiro atômico ao framebuffer mais novo a cada ciclo de 41,6 ms.
- Control roda em prioridade baixa e publica decisões em variáveis atômicas que as outras tarefas leem.
- Hot path (Capture, TX) usa SRAM interna para estado de controle; só framebuffers JPEG vivem em PSRAM.

## 4. Pipeline de Captura

### 4.1 Configuração da OV2640

| Parâmetro | Valor | Justificativa |
|---|---|---|
| `pixel_format` | `PIXFORMAT_JPEG` | Compressão por hardware do sensor |
| `frame_size` | `FRAMESIZE_QVGA` (320×240) | Casa com display do RX, sem resize em CPU |
| `xclk_freq_hz` | 20 MHz | Estável, suporta >24 fps em QVGA JPEG |
| `fb_count` | 3 | Triple buffer |
| `fb_location` | `CAMERA_FB_IN_PSRAM` | 3 × ~12 KB cabe folgado |
| `grab_mode` | `CAMERA_GRAB_LATEST` | Descarta quadro velho se TX não consumiu |
| `jpeg_quality` | variável (5..63) | Controlado por `adaptation` |

### 4.2 Mecânica do triple buffer

Driver `esp32-camera` já rotaciona internamente com `GRAB_LATEST`. A task Capture publica o último `camera_fb_t*` em `latest_fb` atômico; a task TX troca atômico no início de cada ciclo, consome, e a Capture devolve o anterior na próxima iteração.

```c
// Capture
while (true) {
    camera_fb_t *fb = esp_camera_fb_get();
    atomic_store(&latest_fb, (uintptr_t)fb);
    if (prev_fb) esp_camera_fb_return(prev_fb);
    prev_fb = fb;
}

// TX
camera_fb_t *fb = (camera_fb_t*)atomic_exchange(&latest_fb, 0);
if (fb) transmit_jpeg(fb->buf, fb->len);
```

### 4.3 Cadência

Captura free-running na taxa natural do sensor (~25-30 fps em QVGA JPEG @ XCLK 20 MHz). TX pauta o ritmo com `vTaskDelayUntil` a 41,6 ms. Se captura > TX, drop silencioso. Se TX > captura, TX reutiliza último frame (raro neste cenário).

### 4.4 Métricas publicadas pela Capture

Lidas pela `metrics`:
- `captures_total`
- `captures_dropped` (publica novo `latest_fb` antes da TX ler)
- `last_capture_time_us`
- `last_jpeg_size_bytes`

## 5. Compressão e Adaptação de Qualidade

### 5.1 API do quantizer

```c
sensor_t *s = esp_camera_sensor_get();
s->set_quality(s, q);  // 0..63, menor = melhor qualidade. Vale do próximo frame.
```

### 5.2 Cinco níveis discretos

| Nível | quality | fps alvo | KB/frame esperado | Mbps |
|---|---|---|---|---|
| L0 (alta) | 10 | 24 | ~14 | 2.7 |
| L1 (padrão) | 16 | 24 | ~10 | 1.9 |
| L2 (média) | 24 | 24 | ~7 | 1.3 |
| L3 (baixa) | 32 | 12 | ~5 | 0.5 |
| L4 (mínima) | 40 | 6 | ~3 | 0.15 |
| PAUSED | — | 0 | — | 0 |

L0–L2 mexem só no quantizer (mantendo 24 fps). L3 corta fps pela primeira vez. L4 é último recurso antes da pausa. Boot inicial em **L1**.

### 5.3 Lógica de transição

Roda na task Control a cada 500 ms ao receber `MSG_TELEMETRY`:

```
delivery_ratio = frames_ok_last_period / frames_esperados_no_periodo

se delivery < 0.85 por 2 ciclos consecutivos        → desce 1 nível
se delivery > 0.97 e rssi > -70 por 6 ciclos        → sobe 1 nível
caso contrário                                       → mantém

Casos especiais:
  rssi < -85 dBm por 3 ciclos                       → pula para L4
  delivery == 0 por 4 ciclos (2s sem nada)          → PAUSED + tenta re-handshake
  saída de PAUSED                                    → volta para L4, sobe normalmente
```

Histerese assimétrica deliberada: descer rápido (2 ciclos), subir lento (6 ciclos). Evita oscilação em link borderline.

### 5.4 Estado exposto

```c
typedef struct {
    uint8_t  jpeg_quality;
    uint8_t  fps_target;
    uint8_t  level;            // L0..L4 / PAUSED
    uint32_t level_changed_at; // ms desde boot
} adapt_state_t;
```

## 6. Transporte (Pure ESP-NOW)

### 6.1 Topologia

Ambos os peers em Wi-Fi STA **sem associar a nenhum AP**:

```c
esp_wifi_set_mode(WIFI_MODE_STA);
esp_wifi_start();
esp_wifi_set_channel(6, WIFI_SECOND_CHAN_NONE);
```

Sem SoftAP, sem DHCP, sem stack IP. ESP-NOW carrega todo o tráfego, encriptado via PMK/LMK acordados no pairing.

### 6.2 Multiplexação por tipo

```c
typedef enum : uint8_t {
    MSG_VIDEO_FRAG = 0x10,   // TX → RX (~1000 pkt/s no L1)
    MSG_TELEMETRY  = 0x20,   // RX → TX (2 Hz)
    MSG_JOYSTICK   = 0x30,   // RX → TX (30-60 Hz)
    MSG_COMMAND    = 0x40,   // ambos (raro)
} msg_type_t;

typedef struct __attribute__((packed)) {
    uint8_t type;
    uint8_t seq;   // sequência por tipo, wrap em 256
    // payload específico segue
} esnow_hdr_t;
```

### 6.3 Payload por tipo

**MSG_VIDEO_FRAG** (TX→RX, até 250 B):

```c
typedef struct __attribute__((packed)) {
    esnow_hdr_t hdr;          // type=0x10, seq
    uint16_t frame_id;        // wrap 65535
    uint8_t  frag_idx;        // 0..frag_total-1
    uint8_t  frag_total;      // tipicamente 30-50, máx 64
    uint16_t jpeg_size;       // tamanho total do JPEG
    uint16_t payload_len;     // bytes neste fragmento (≤240 normal, ≤236 no frag 0)
    // se frag_idx == 0: uint32_t tx_emission_ms  (timestamp do TX)
    uint8_t  data[];          // payload JPEG
} video_frag_t;
```

| Item | Valor |
|---|---|
| Payload ESP-NOW | 250 B |
| `esnow_hdr_t` | 2 B |
| `video_frag_t` (sem `data`) | 8 B |
| `tx_emission_ms` (só no frag 0) | +4 B |
| Dados úteis: frag 0 | **236 B** (250 − 2 − 8 − 4) |
| Dados úteis: demais frags | **240 B** (250 − 2 − 8) |
| Quadro típico L1 (~10 KB) | ~42 fragmentos |
| Quadro máximo (~15 KB, L0) | até 64 fragmentos |
| Taxa de pacotes @ 24 fps L1 | ~1000 pkt/s |

**MSG_JOYSTICK** (RX→TX, ~14 B): `esnow_hdr_t` + `int16 axis_x` + `int16 axis_y` + `uint16 buttons` + `uint32 timestamp_ms`.

**MSG_TELEMETRY** (RX→TX, ~24 B):

```c
typedef struct __attribute__((packed)) {
    esnow_hdr_t hdr;
    uint16_t frames_ok_last_period;
    uint16_t frames_dropped_last_period;
    int8_t   rssi_avg_dbm;
    uint16_t last_frame_id_complete;
    uint32_t last_frame_tx_ts_ms;     // ecoa o tx_emission_ms do último frame entregue
    uint16_t rx_age_ms;               // millis_rx - assembly_complete_time
    uint8_t  level_observed;
} telemetry_t;
```

**MSG_COMMAND** (qualquer direção, ≤30 B): `cmd_id` (1 B) + `ack_required` (1 B) + payload variável.

### 6.4 Modo de envio do vídeo

`esp_now_send()` em loop por fragmento, sem esperar callback entre fragmentos (fire-and-forget). Callback `tx_cb` só incrementa contador local de pacotes enfileirados pelo rádio (métrica).

### 6.5 Coexistência interna

Joystick a 60 Hz = ~60 pkt/s (≈840 B/s); telemetria a 2 Hz = ~2 pkt/s. Total <70 pkt/s no caminho RX→TX, irrelevante perto dos ~1000 pkt/s do vídeo. Sem priorização explícita necessária.

### 6.6 Sem CRC na app

802.11 FCS já cobre integridade do pacote. Camada de app só valida `frame_id`/`frag_idx`/`jpeg_size`/`payload_len`.

## 7. Protocolo de Reassembly e Skip-Drop

Esta seção define o **contrato do wire protocol** que o TX produz. RX é spec separada, mas a lógica aqui descreve o que o TX precisa garantir na emissão.

### 7.1 Estado mantido no RX

```c
typedef struct {
    uint16_t frame_id;            // 0xFFFF = idle
    uint8_t  frag_total;
    uint16_t jpeg_size;
    uint64_t frags_received_mask; // bit i = frag_idx i chegou
    uint8_t  frags_received_count;
    uint32_t first_frag_rx_ms;
    uint32_t tx_emission_ms;      // do frag 0
    uint8_t  buffer[16384];       // PSRAM
} reasm_t;
```

### 7.2 Máquina de estado por pacote

```
on MSG_VIDEO_FRAG(hdr):
    fid_diff = (hdr.frame_id - reasm.frame_id) mod 65536

    if reasm.frame_id == 0xFFFF or (fid_diff > 0 and fid_diff < 32768):
        # quadro novo — começa fresh
        if reasm.frame_id != 0xFFFF and reasm.frags_received_count < reasm.frag_total:
            stats.frames_dropped++
        reasm.frame_id = hdr.frame_id
        reasm.frag_total = hdr.frag_total
        reasm.jpeg_size = hdr.jpeg_size
        reasm.frags_received_mask = 0
        reasm.frags_received_count = 0
        reasm.first_frag_rx_ms = millis()

    elif fid_diff >= 32768:
        stats.frags_late++; return        # frag de quadro velho

    # mesmo frame_id atual
    if bit hdr.frag_idx is set in reasm.frags_received_mask:
        return                            # duplicata

    if hdr.frag_idx == 0:
        reasm.tx_emission_ms = hdr.tx_emission_ms
        offset = 0                                # data area de 236 B
    else:
        offset = 236 + (hdr.frag_idx - 1) * 240   # frags 1..N de 240 B cada

    copy hdr.data (hdr.payload_len bytes) to reasm.buffer[offset]
    set bit hdr.frag_idx; reasm.frags_received_count++

    if reasm.frags_received_count == reasm.frag_total:
        deliver(reasm.buffer, reasm.jpeg_size)
        stats.frames_ok++
        stats.assembly_ms_last = millis() - reasm.first_frag_rx_ms
        reasm.frame_id = 0xFFFF
```

### 7.3 Watchdog skip-drop (timer 10 ms no RX)

```
if reasm.frame_id != 0xFFFF and (millis() - reasm.first_frag_rx_ms) > 30:
    stats.frames_dropped++
    reasm.frame_id = 0xFFFF
```

Timeout 30 ms: ~2× o tempo nominal de chegada de um quadro (10-15 ms). Esperar mais atrasa o próximo quadro da cadência de 41,6 ms.

### 7.4 Estimativa de latência

Sem clock sync. TX carrega `tx_emission_ms` no frag 0 de cada quadro. RX ecoa de volta na telemetria o `last_frame_tx_ts_ms` + `rx_age_ms` (idade do último frame entregue no momento de mandar a telemetria). TX calcula:

```c
latency_ms = (now_tx_ms - last_frame_tx_ts_ms) - rx_age_ms - typical_telemetry_transit_ms
```

Não é precisa ao ms (viés constante do transit da telemetria), mas é estável o suficiente para alimentar a escada de fallback e gerar p50/p99 das builds.

## 8. Pareamento BLE e Boot Sequence

### 8.1 Estado persistente em NVS (namespace `pair`)

| Chave | Tipo | Conteúdo |
|---|---|---|
| `peer_mac` | blob 6 B | MAC do RX |
| `pmk` | blob 16 B | ESP-NOW Primary Master Key |
| `lmk` | blob 16 B | ESP-NOW Local Master Key do peer |
| `channel` | u8 | Canal Wi-Fi (default 6) |
| `paired_at` | u32 | Timestamp do pairing |

Sem `peer_mac` = nunca pareado = entra em PAIRING no boot.

### 8.2 State machine do boot

```
POWER ON
  → Init NVS + Wi-Fi STA + set channel
  → Botão segurado >5s?
       sim → FACTORY RESET (limpa NVS) → PAIRING
       não → peer_mac em NVS?
              não → PAIRING
              sim → carrega peer + setup ESP-NOW com PMK/LMK → RUNNING
```

### 8.3 Modo PAIRING (BLE)

1. TX desliga ESP-NOW; inicia BLE peripheral com service `0xDR06`:
   - `0x01` (read): MAC do TX + canal sugerido
   - `0x02` (notify): PIN gerado de 6 dígitos
   - `0x03` (write): MAC do RX + ACK do PIN
2. RX entra em pairing por botão; escaneia BLE; conecta; lê `0x01`.
3. TX gera PIN aleatório (`esp_fill_random`), envia via notify `0x02`.
4. RX exibe PIN no TFT em fonte grande.
5. Usuário lê PIN no RX e **pressiona botão do TX** para confirmar (validação de proximidade física, sem teclado).
6. TX gera PMK e LMK (16 B aleatórios cada); envia + ACK via característica.
7. RX escreve seu MAC em `0x03`; salva tudo em NVS.
8. TX recebe MAC do RX, salva em NVS, `esp_restart()`.
9. RX salva, `esp_restart()`.
10. Ambos sobem no caminho normal e entram em RUNNING.

Timeout do PAIRING: 60 s sem completar → restart.

### 8.4 LED indicator (TX)

| Estado | Padrão |
|---|---|
| BOOT | piscando rápido (10 Hz) <1 s |
| PAIRING | pisca azul lento (1 Hz) |
| RUNNING — L0/L1 | verde fixo |
| RUNNING — L2/L3 | pisca verde 2 Hz |
| PAUSED | pisca vermelho 5 Hz |
| FACTORY RESET | apagado 2 s antes de PAIRING |

GPIO livre no ESP32-S3-CAM (ex.: GPIO48 do LED on-board). RGB se houver; monocromático verde+vermelho serve.

### 8.5 Botão (TX)

- Press curto (<1 s) em RUNNING: envia `MSG_COMMAND{cmd=PING}` (debug)
- Press curto em PAIRING: confirma PIN
- Held 5-10 s no boot: factory reset
- GPIO com pull-up interno; debounce 30 ms em software

### 8.6 Encriptação ESP-NOW pós-pairing

```c
esp_now_set_pmk(pmk);
esp_now_peer_info_t peer = {
    .channel = nvs.channel,
    .ifidx = WIFI_IF_STA,
    .encrypt = true,
    .lmk = nvs.lmk,
};
memcpy(peer.peer_addr, nvs.peer_mac, 6);
esp_now_add_peer(&peer);
```

Vizinho hostil em alcance: sem PMK/LMK não consegue spoofar joystick nem decodificar vídeo. Overhead ~3% no driver, irrelevante.

### 8.7 Boot timing-alvo

| Fase | Duração |
|---|---|
| Init NVS + Wi-Fi STA | ~150 ms |
| Carregar peer + setup ESP-NOW | ~50 ms |
| Init câmera | ~300 ms |
| **Primeiro frame no ar** | **~500 ms desde power-on** |

## 9. Estrutura de Módulos do Firmware

### 9.1 Árvore do projeto

```
camera-drone/
├── CMakeLists.txt
├── sdkconfig.defaults
├── partitions.csv
├── main/
│   ├── CMakeLists.txt
│   └── app_main.c              # bootstrap, decide PAIRING vs RUNNING
└── components/
    ├── app_state/              # estado atômico compartilhado
    ├── pair_store/             # NVS read/write
    ├── camera_pipeline/        # OV2640 + triple buffer
    ├── link_transport/         # ESP-NOW + multiplex + fragmentação
    ├── pairing_ble/            # fluxo BLE de pareamento
    ├── adaptation/             # escada fallback + decisão de nível
    ├── telemetry_rx/           # processa MSG_TELEMETRY, calcula latência
    ├── indicator/              # LED + botão
    └── metrics/                # contadores + histograma de latência
```

### 9.2 Dependências

```
            main
             │
   ┌─────────┼──────────────────────────────┐
   pair_store    pairing_ble       camera_pipeline
       │            │                       │
       └───►   link_transport ◄─────────────┘
                  │    │
       ┌──────────┘    └──────────►
       adaptation              telemetry_rx
             │                       │
             └────────►◄─────────────┘
                  app_state ◄────► indicator
                       ▲
                       │
                    metrics
```

Regras:
- `app_state` não depende de nada; todos leem/escrevem via API atômica.
- `pair_store` só depende de NVS.
- `link_transport` não conhece adaptation nem telemetry_rx; publica msgs recebidas via callback registrável.
- `adaptation` não conhece o transporte; só lê stats e escreve `app_state`.
- `pairing_ble` é usado apenas pelo main e nunca coexiste no rádio com `link_transport`.

### 9.3 APIs públicas

**app_state.h**

```c
typedef enum { LINK_INIT, LINK_PAIRING, LINK_RUNNING, LINK_PAUSED } link_state_t;
typedef enum { L0=0, L1, L2, L3, L4, L_PAUSED } adapt_level_t;

void           app_state_init(void);
link_state_t   app_state_get_link(void);
void           app_state_set_link(link_state_t);
adapt_level_t  app_state_get_level(void);
void           app_state_set_level(adapt_level_t);
uint8_t        app_state_get_jpeg_quality(void);
uint8_t        app_state_get_fps_target(void);
```

**pair_store.h**

```c
typedef struct {
    uint8_t  peer_mac[6];
    uint8_t  pmk[16];
    uint8_t  lmk[16];
    uint8_t  channel;
    uint32_t paired_at;
} pair_info_t;

esp_err_t pair_store_init(void);
bool      pair_store_has_peer(void);
esp_err_t pair_store_load(pair_info_t *out);
esp_err_t pair_store_save(const pair_info_t *in);
esp_err_t pair_store_clear(void);
```

**camera_pipeline.h**

```c
esp_err_t     camera_pipeline_init(void);
esp_err_t     camera_pipeline_start(void);
void          camera_pipeline_stop(void);
camera_fb_t * camera_pipeline_take_latest(void);
void          camera_pipeline_return(camera_fb_t *);
void          camera_pipeline_set_quality(uint8_t q);
```

**link_transport.h**

```c
typedef void (*lt_rx_cb_t)(uint8_t msg_type, const uint8_t *payload, size_t len, int8_t rssi);

esp_err_t link_transport_init(const pair_info_t *peer);
esp_err_t link_transport_start(void);
void      link_transport_stop(void);
esp_err_t link_transport_register_rx(uint8_t msg_type, lt_rx_cb_t cb);
esp_err_t link_transport_send_video_frame(uint16_t frame_id, const uint8_t *jpeg, size_t len, uint32_t tx_ts_ms);
esp_err_t link_transport_send(uint8_t msg_type, const uint8_t *payload, size_t len);
```

**pairing_ble.h**

```c
typedef void (*pairing_done_cb_t)(const pair_info_t *result, void *user);

esp_err_t pairing_ble_start(pairing_done_cb_t cb, void *user);
void      pairing_ble_stop(void);
```

**adaptation.h**

```c
typedef struct {
    uint16_t frames_ok;
    uint16_t frames_dropped;
    int8_t   rssi_avg;
    uint16_t latency_p50_ms;
} adapt_input_t;

void adaptation_init(void);
void adaptation_feed(const adapt_input_t *stats);
```

**telemetry_rx.h**

```c
void telemetry_rx_init(void);   // registra cb em link_transport p/ MSG_TELEMETRY
```

**indicator.h**

```c
typedef void (*button_event_cb_t)(uint32_t press_duration_ms);

esp_err_t indicator_init(button_event_cb_t cb);
void      indicator_refresh(void);
```

**metrics.h**

```c
void metrics_init(void);
void metrics_count(const char *name);
void metrics_observe_latency(uint16_t ms);
void metrics_dump_log(void);
```

### 9.4 Princípio de tamanho

Alvo: cada `.c` <300 linhas. Se `link_transport.c` passar disso, dividir em `link_transport_video.c` + `link_transport_ctrl.c` mantendo a mesma API pública.

### 9.5 Testabilidade

- **Host tests:** `pair_store`, `adaptation`, `metrics`, lógica de fragmentação/reassembly. Mocks de NVS/transporte. `app_state` atomics viram variáveis normais em single-thread.
- **On-target tests:** `camera_pipeline`, `link_transport`, `pairing_ble`, `indicator`. Smoke tests apenas.
- Framework: `Unity` (ESP-IDF). Testes host em `idf.py` com target `linux` quando possível; senão pytest+cffi via `.so`.

## 10. Métricas e Critérios de Sucesso

### 10.1 Métricas obrigatórias

| Métrica | Origem | Janela | Publicação |
|---|---|---|---|
| `fps_avg` | metrics: `frames_tx_ok / janela` | 10 s deslizante | log + `MSG_COMMAND{STATS}` |
| `fps_min` | menor `fps_inst` (1 s) | desde boot | log + dump |
| `latency_p50_ms` | histograma | 10 s | log + telemetria |
| `latency_p99_ms` | histograma | 10 s | log + telemetria |
| `drop_rate` | `1 − (frames_ok_rx / frames_emitted_tx)` na janela | 10 s | log + telemetria |
| `current_level` | app_state | instantâneo | log + telemetria |
| `current_rssi` | média do RSSI reportado pelo RX | 1 s | telemetria |
| `link_uptime_s` | desde último PAUSED→RUNNING | acumulado | log |
| `pauses_count` | nº transições para PAUSED | desde boot | log |
| `reconnect_p95_ms` | duração PAUSED→RUNNING | histograma | log |

### 10.2 Histograma de latência

Buckets fixos sem ponto flutuante:

```c
static const uint16_t LAT_BUCKETS[] = {
    10, 20, 30, 40, 50, 60, 80, 100, 150, 200, 300, 500, 1000
};
static uint32_t lat_counts[14];

void metrics_observe_latency(uint16_t ms) {
    for (int i = 0; i < 13; i++) {
        if (ms <= LAT_BUCKETS[i]) { lat_counts[i]++; return; }
    }
    lat_counts[13]++;
}
```

p50/p99 calculados por varredura cumulativa — O(13).

### 10.3 Log periódico (a cada 10 s)

```
I (12345) METRICS: fps=23.8 min=18 lat_p50=42 p99=88 drop=0.4% lvl=L1 rssi=-62 up=125s
```

Uma linha, parsável por watchdog externo (futuro).

### 10.4 Comando de dump

`MSG_COMMAND{cmd=STATS_DUMP}` retorna snapshot completo (todos contadores + histograma). Usado pelo bench de validação.

### 10.5 Critérios de sucesso → método

| Critério (CLAUDE.md) | Como medir | Aceite |
|---|---|---|
| 24 fps sustentados ≥ 10 min | rodar 10 min; `fps_avg ≥ 23.5` e `fps_min ≥ 20` | ambos passam |
| Latência <100 ms (p95) | `latency_p99 < 100` (p99 mais conservador) | passa |
| Frames entregues >99% | `drop_rate < 1.0%` | passa |
| Reconexão <2 s | provocar 5 quedas (`esp_wifi_stop()` no RX por 1 s + start, ou power-cycle); `reconnect_p95_ms < 2000` | passa |
| 30 min sem throttling | rodar 30 min; `temp_max < 80 °C` e `fps_min > 20` | passa |

### 10.6 Bench automatizado

Script Python no host, comunica com TX via UART (logs) e ESP-NOW via PC bridge (follow-up). Por enquanto, dump manual via comando, comparando contra os limiares acima. Cada commit que toca firmware roda o bench de 10 min antes do PR.

### 10.7 Instrumentação adicional

- ESP-IDF trace nos hot paths via `ESP_LOGD`, default INFO; debug builds em DEBUG.
- `heap_caps_get_free_size(MALLOC_CAP_INTERNAL)` + `uxTaskGetStackHighWaterMark` exportados em `STATS_DUMP`.
- `temperature_sensor_read_celsius()` em `metrics` a cada 10 s.
- `esp_task_wdt_init` com timeout 5 s; Capture e TX registradas. Trava → reboot + log de pânico.

## 11. Itens Fora de Escopo (follow-ups)

- **Hardware de alimentação Li-Po + boost + monitoração de bateria.** Vai para spec de hardware separada. Firmware só adiciona leitura de ADC quando o hardware existir.
- **Firmware do RX** (display TFT, decodificação JPEG, render, input de joystick + botões). Spec separada, consome o wire protocol definido aqui (Seção 7).
- **OTA via ESP-NOW.** Partição `ota` está reservada em `partitions.csv` mas o fluxo OTA não é implementado nesta entrega.
- **Bridge para PC via UART/USB** para automação de testes além do dump manual.
- **Telemetria estruturada para sistema externo** (Grafana, MQTT) — fica para quando houver bateria + caso de uso real fora da bancada.
- **Modo Long-Range do ESP-NOW** como fallback de último recurso (sacrifica fps por alcance). Vale revisitar se os testes de campo mostrarem que o link nominal não cobre o cenário operacional.

## 12. Restrições de Projeto (vindas do CLAUDE.md)

- Framework: ESP-IDF (preferido); Arduino Core como alternativa não usada nesta spec.
- Bibliotecas-chave: `esp32-camera`, `esp_now`, `nvs_flash`, `esp_wifi`, `bt`/`nimble`, `esp_timer`.
- Versionamento: Git, commits convencionais.
- Métricas obrigatórias por build estão consolidadas em §10.1.
