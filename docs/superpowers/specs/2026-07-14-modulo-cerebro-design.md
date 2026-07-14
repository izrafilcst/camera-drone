# Spec — Módulo Cérebro (cérebro + olhos + corpo)

> Evolução do **Módulo TX** ([`2026-05-25-modulo-tx-design.md`](2026-05-25-modulo-tx-design.md)).
> Data: 2026-07-14 · Status: aprovado em brainstorm, pronto para plano de implementação.

---

## 1. Contexto e motivação

O repositório nasceu como **módulo TX de câmera**: OV2640 → JPEG → fragmenta → ESP-NOW → RX com display (V0 entregue e medido, ~24 fps).

Dois fatos motivam a virada:

1. **A câmera OV2640 foi destruída.** A parte de vídeo fica naturalmente em pausa — o que libera a bancada para trabalhar em tudo que **não** depende da câmera.
2. **Mudança de visão.** O ESP32-S3-CAM deixa de ser "firmware de câmera do drone" e passa a ser um **módulo cérebro+olhos+corpo reutilizável** do projeto maior: recebe **comandos de controle**, aciona um **corpo** (atuadores), e — quando houver câmera — transmite **vídeo**. Diferentes "corpos" de robô plugam no mesmo cérebro.

Esta spec cobre **a fatia arquitetural** que estabelece essas fronteiras. Corpo real, ESP-NOW de controle, co-processador de longo alcance e vídeo ficam como fatias seguintes já previstas na arquitetura.

---

## 2. Decisões fixadas (do brainstorm)

| # | Decisão | Escolha |
|---|---|---|
| 1 | Papel do celular | **Controle remoto** (não é fonte de vídeo). — **e depois removido desta fase** |
| 2 | "Hardware físico" que controla | O **módulo RX** ganha controles (joystick/botões) e comanda via **ESP-NOW** |
| 3 | Controladores simultâneos? | **Exclusivos por sessão** originalmente; com BLE fora, ESP-NOW e UART **podem coexistir** (arbitragem resolve) |
| 4 | Corpo da 1ª versão | **Nenhum atuador real** — `body_stub` testável; foco em arquitetura |
| 5 | Alcance alvo | **Longo alcance (100 m – km)** → backend prioritário é **co-processador RC (ExpressLRS/CRSF via UART)** |
| 6 | Celular/BLE | **Descartado** nesta fase |
| 7 | Agnosticismo | Cérebro **agnóstico ao mecanismo**, mas **ciente da identidade** (qual fonte, qual corpo) |
| 8 | 1ª fatia | **Mínima**: só `control_source_test` prova o fluxo ponta-a-ponta; um corpo (`body_stub`) |

### Princípio-guia

> **O cérebro é agnóstico ao MECANISMO (qual rádio, qual atuador), mas CIENTE da IDENTIDADE (qual fonte mandou o comando, qual corpo está plugado).**

Mecanismo (rádio/atuador) é detalhe de backend, trocável por deployment. Identidade é **dado de primeira classe** que o cérebro usa para política: arbitrar entre fontes, telemetria por origem, e adaptar o mapeamento ao corpo detectado.

---

## 3. Objetivos e não-objetivos

### Objetivos (desta fatia)
- Barramento de controle unificado, agnóstico de transporte, com **identidade da fonte** em cada comando.
- Interface de **corpo** plugável, com identidade/capacidades e **mapeamento comando→atuação dentro do corpo**.
- `brain_loop` que consome o bus, aplica no corpo e roda **watchdog de failsafe**.
- **Boot com câmera opcional** — o firmware sobe e opera controle sem OV2640.
- Uma fonte real de bancada (`control_source_test`) que prova o fluxo ponta-a-ponta **sem segundo rádio**.
- Cobertura de testes host para a lógica pura (bus, arbitragem, failsafe, mapeamento do corpo).

### Não-objetivos (fatias futuras / fora de escopo)
- ❌ Controle por celular / BLE (descartado).
- ❌ Atuadores reais / segundo corpo (`body_diff2` etc.).
- ❌ `control_source_espnow` (RX→TX) — próxima fatia, junto com firmware do RX.
- ❌ `control_source_uart` / CRSF real — só interface + esqueleto agora.
- ❌ Vídeo de longo alcance e segundo destino de vídeo — pesquisa/backend futuro (ver §9).
- ❌ Detecção de corpo por assinatura de hardware — encaixe reservado, seleção por Kconfig agora.
- ❌ Criptografia, telemetria RX→TX, persistência de config em NVS.

---

## 4. Arquitetura

```
  RX (joystick) ──ESP-NOW──┐   [futuro]
  Co-proc RC ────UART/CRSF──┤   [futuro/esqueleto]
                            │
  Bancada ───────serial─────┤► [control_source_*] ──► control_bus ──► brain_loop ──► [body_iface] ──► corpo
                            │   (cada comando carrega   (fila +            │  (mapeia p/ corpo detectado)
                            │    IDENTIDADE da fonte)   arbitragem)        └─► watchdog ──► body->stop() (failsafe)
                            │
  OLHOS: câmera (opcional) ─┴─► video_output (encaixe) ──► [destino atual: ESP-NOW/RX quando houver câmera]
```

Quatro fronteiras limpas:

- **Nervos (control-in):** `control_source_*` → `control_bus`. Backends plugáveis; cada comando taggeado com a fonte.
- **Cérebro:** `brain_loop` — arbitra fonte ativa, aplica no corpo, garante failsafe.
- **Corpo (control-out):** `body_iface_t` — o corpo se descreve e traduz comando em atuação internamente.
- **Olhos (opcional):** `camera_pipeline` → `video_output` — condicional à presença de câmera; encaixe para destinos futuros.

---

## 5. Componentes

| Componente | Papel | Estado |
|---|---|---|
| `control_bus` | schema `control_command_t` + interface `control_source` + arbitragem (1 mestre + failover) + lógica de failsafe. Lógica pura. | **novo** |
| `control_source_test` | backend de bancada: injeta comandos por serial/timer → bus | **novo** |
| `control_source_espnow` | backend: RX→TX via ESP-NOW (recv_cb decodifica → bus) | **futuro** (não nesta fatia) |
| `control_source_uart` | backend: co-proc CRSF/ELRS → bus | **novo (só interface + esqueleto)** |
| `body` | `body_iface_t` (init/apply/stop/describe) + `body_stub` | **novo** |
| `camera_pipeline` | init **não-fatal** sem câmera; vídeo condicional | **alterado** |
| `video_output` | encaixe conceitual para destinos de vídeo futuros — **não construído nesta fatia** (câmera ausente, intestável) | **futuro** |
| `app_main` | orquestrador: init → seleciona fonte → sobe corpo → `brain_loop` c/ watchdog; câmera só se presente | **reescrito** |
| `app_state` | ganha estado de sessão/modo e de link de controle (up/stale) | **alterado** |
| `link_transport`, `frag_codec`, `metrics`, `pair_store`, `pairing_ble` | mantidos; `pairing_ble` fica ocioso nesta fatia (BLE fora do runtime de controle) | **reaproveitados** |

---

## 6. Contratos (APIs)

### 6.1 Comando unificado — carrega a origem

```c
typedef enum {
    CTRL_SRC_NONE = 0,
    CTRL_SRC_TEST,          // bancada (serial/timer)
    CTRL_SRC_ESPNOW_RX,     // módulo RX (futuro)
    CTRL_SRC_CRSF_UART,     // co-proc ELRS (futuro)
} control_source_id_t;

typedef struct {
    control_source_id_t src;     // QUEM mandou — identidade de primeira classe
    uint8_t   src_instance;      // se houver >1 do mesmo tipo
    int16_t   axis[4];           // -1000..+1000 (throttle, steer, aux1, aux2)
    uint16_t  buttons;           // bitmask de botões momentâneos/toggle
    uint8_t   seq;               // sequência p/ ordenação e dedup
    uint32_t  src_ts_ms;         // timestamp da origem (latência/telemetria)
} control_command_t;
```

Convenção de eixos (interpretada **pelo corpo**, não pelo cérebro): `axis[0]`=throttle, `axis[1]`=steer, `axis[2..3]`=auxiliares. CRSF (16 canais 11-bit) mapeia para esse vetor no backend `uart`.

### 6.2 Barramento de controle

```c
void control_bus_init(void);

// Fontes submetem comandos (thread/ISR-aware conforme backend).
void control_bus_submit(const control_command_t *cmd);

// Cérebro consome o comando da fonte-mestre ativa.
// Retorna false se não há comando fresco (→ failsafe).
bool control_bus_take_active(control_command_t *out, uint32_t now_ms, uint32_t timeout_ms);

// Identidade da fonte que está no comando (telemetria/observabilidade).
control_source_id_t control_bus_active_source(void);

// Prioridade de arbitragem (mestre = fonte fresca de maior prioridade).
void control_bus_set_priority(const control_source_id_t *list, size_t n);
```

**Arbitragem — "um mestre por vez com failover":** cada `submit` registra o `now_ms` da última mensagem por fonte e deduplica por `seq`. O mestre ativo é a fonte **fresca** (última mensagem dentro de `timeout_ms`) de **maior prioridade**. Se o mestre fica obsoleto, faz *failover* para a próxima fonte fresca; se nenhuma está fresca, `take_active()` retorna `false` e o cérebro aciona failsafe.

### 6.3 Corpo — se identifica e se descreve

```c
typedef enum { BODY_NONE = 0, BODY_STUB, BODY_DIFF2, BODY_SERVO_PANTILT } body_id_t;

typedef struct {
    body_id_t   id;
    const char *name;
    uint8_t     n_axes;   // quantos eixos o corpo usa
    uint16_t    caps;     // bitmask de capacidades
} body_descriptor_t;

typedef struct {
    esp_err_t (*init)(void);
    void      (*apply)(const control_command_t *cmd);  // mapeia cmd → atuação DO corpo
    void      (*stop)(void);                            // failsafe / estado neutro
    const body_descriptor_t* (*describe)(void);         // identidade + capacidades
} body_iface_t;

// Seleção do corpo ativo — compile-time (Kconfig) agora.
// Encaixe futuro: body_probe() lê assinatura de HW (resistor de ID / strap / EEPROM I2C).
const body_iface_t* body_active(void);
```

`body_stub` mapeia `axis[0]/axis[1]` em mixagem diferencial (`L = throttle + steer`, `R = throttle − steer`, saturado) e expõe o resultado por log + LED proporcional; `stop()` → `L=R=0` e LED em estado neutro.

### 6.4 Câmera opcional

```c
// init deixa de abortar: retorna erro que o main tolera.
esp_err_t camera_pipeline_init(void);   // ESP_ERR_NOT_FOUND se sem sensor
bool      camera_pipeline_present(void);
```

`app_main` loga aviso e marca `app_state` como "sem olhos" em vez de `ESP_ERROR_CHECK`. Tasks de vídeo só sobem se `camera_pipeline_present()`.

---

## 7. Fluxo de execução

### 7.1 Boot

```
app_state_init + metrics_init + control_bus_init + nvs_flash_init
  │
  ├── seleciona fonte(s) ativa(s) via Kconfig  (default nesta fatia: CTRL_SRC_TEST)
  ├── control_bus_set_priority(...)
  ├── body_active()->init()          ← body_stub
  │
  ├── camera_pipeline_init()
  │      ├── presente  → sobe o path atual de vídeo (câmera→ESP-NOW)
  │      └── ausente   → LOGW "sem olhos", segue só com controle
  │
  ├── start das fontes (control_source_test_start(), ...)
  └── xTaskCreatePinnedToCore(brain_loop, Core 1)
```

### 7.2 `brain_loop` (período ~20 ms / 50 Hz)

```
now = now_ms()
if control_bus_take_active(&cmd, now, CONTROL_TIMEOUT_MS):
    body->apply(&cmd)
    metrics: cmd aplicado + fonte ativa
else:
    body->stop()          // FAILSAFE — nenhuma fonte fresca
delay(CONTROL_PERIOD_MS)
```

O watchdog é **transport-independente**: todo backend herda failsafe de graça. `CONTROL_TIMEOUT_MS` default 300 ms.

---

## 8. Configuração (Kconfig)

```
menu "Módulo Cérebro"
  choice  FONTE-MESTRE default (TEST | ESPNOW_RX | CRSF_UART)   # default: TEST
  bool    ENABLE_SOURCE_TEST      default y
  int     CONTROL_TIMEOUT_MS      default 300
  int     CONTROL_PERIOD_MS       default 20
  choice  CORPO ATIVO             default BODY_STUB
endmenu
```

Seleção por compile-time casa com o padrão `#define` já usado (`RX_MAC_HARDCODED`) e evita inventar menu/persistência agora. Strap/NVS ficam como encaixe reservado.

---

## 9. Realidade de longo alcance (registro, fora do escopo de implementação)

No alcance de km, **controle e vídeo são links separados** e o vídeo normalmente **não passa pelo ESP32**:

| Necessidade | Solução real a km | Passa no S3? |
|---|---|---|
| Controle | **ExpressLRS / TBS Crossfire** (2.4/900 MHz), CRSF por UART. ~5–15 ms. | Sim (co-proc → UART) |
| Vídeo analógico | FPV 5.8 GHz (VTX+câmera dedicados). Degrada suave. | **Não** — bypassa o MCU |
| Vídeo digital | DJI O3/O4, Walksnail, HDZero (air unit própria). | **Não** |
| Vídeo por LTE | Modem 4G (SIM7600) → servidor → app. Alcance = cobertura, ~300 ms. | Sim (modem no S3/co-proc) |

Vídeo JPEG por Wi-Fi/ESP-NOW **não chega a km**. A arquitetura acomoda isso: o cérebro (CRSF in → corpo out → telemetria) é independente do caminho de vídeo, e `video_output` é um encaixe onde a solução vencedora pluga sem tocar no cérebro. **Decisão de qual backend de vídeo/longo-alcance adotar fica para pesquisa futura.**

---

## 10. Testes

Seguindo o padrão `host_tests/` (Unity/ctest):

| Suite | Cobre |
|---|---|
| `test_control_bus` | arbitragem (mestre por prioridade), failover, obsolescência (staleness/timeout), dedup por `seq` |
| `test_body_stub` | mixagem diferencial throttle+steer→L/R (com saturação), estado neutro em `stop()` |

Backends de rádio (`espnow`, `uart`) e câmera → validação só na placa. `control_source_test` permite validar `brain_loop`+`body_stub` na bancada sem segundo rádio.

---

## 11. Critérios de sucesso (desta fatia)

- [ ] Firmware **sobe e opera** sem câmera conectada (sem reboot/abort).
- [ ] `control_source_test` injeta comandos que chegam ao `body_stub` e produzem ação observável (LED/log).
- [ ] Ao cessar os comandos por > `CONTROL_TIMEOUT_MS`, o corpo entra em **neutro/parado** (failsafe verificável no log).
- [ ] Comando carrega e expõe a **identidade da fonte** (`src`) no log/telemetria.
- [ ] Testes host `test_control_bus` e `test_body_stub` passam no ctest.
- [ ] Docs (`README`, `COMPONENTS.md`) reescritas do enquadramento "TX câmera" para "módulo cérebro+olhos+corpo".

---

## 12. Fatias seguintes (previstas na arquitetura)

1. `control_source_espnow` — caminho reverso RX→TX + firmware de controle no RX.
2. `control_source_uart` (CRSF) real + integração com receptor ExpressLRS (alvo de longo alcance).
3. `body_diff2` e demais corpos reais + detecção por assinatura de hardware (`body_probe`).
4. Backend de vídeo de longo alcance (analógico bypass ou LTE) plugado em `video_output`.
5. Telemetria por origem + política de arbitragem avançada; strap/NVS para seleção de modo.
