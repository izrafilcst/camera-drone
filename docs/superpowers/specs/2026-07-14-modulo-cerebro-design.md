# Spec — Módulo Cérebro (cérebro + olhos + corpo)

> Evolução do **Módulo TX** ([`2026-05-25-modulo-tx-design.md`](2026-05-25-modulo-tx-design.md)).
> Data: 2026-07-14 · Status: aprovado em brainstorm, **revisado por LLM-council**, pronto para plano.
>
> **Revisão do conselho (2026-07-14):** a primitiva de controle passou de *fluxo de eventos*
> (fila + `seq` + dedup + arbitragem) para **registrador de setpoint last-value**. Identidade da
> fonte foi mantida (campo `src`), mas a *maquinaria* de arbitragem/prioridade/failover foi adiada
> até existir uma segunda fonte real. Failsafe passou a ser **detectado pelo cérebro / definido pelo
> corpo**. `control_source_uart` (esqueleto) saiu da 1ª fatia. Renomes: `control_source_test →
> control_source_bench`, `body_stub → body_log`. Adicionado glossário (§0).

---

## 0. Glossário

| Termo | Significado |
|---|---|
| **ESP-NOW** | Protocolo Espressif de troca de pacotes curtos sobre Wi-Fi, sem associação a AP. Baixa latência. |
| **BLE** | Bluetooth Low Energy. |
| **CRSF** | *Crossfire Serial Protocol* — protocolo serial (UART) de rádios RC. Entrega ~16 canais de 11 bits + flags de failsafe/link-quality. |
| **ExpressLRS (ELRS)** / **TBS Crossfire** | Sistemas de rádio-controle de longo alcance (km), open-source (ELRS) ou comercial (Crossfire). Falam CRSF. |
| **FPV** | *First-Person View* — pilotar por vídeo em tempo real. |
| **VTX** / **FPV analógico 5.8 GHz** | Transmissor de vídeo analógico dedicado; degrada suave, nunca "congela". Não passa pelo MCU. |
| **DJI O3/O4, Walksnail, HDZero** | Sistemas de vídeo FPV **digital** (air unit dedicada). Não passam pelo MCU. |
| **LTE / SIM7600** | Modem celular 4G; alcance = cobertura de rede. |
| **DVP** | Interface paralela de câmera (a da OV2640). |
| **NVS** | *Non-Volatile Storage* do ESP-IDF (chave-valor em flash). |
| **ISR** | *Interrupt Service Routine* — código executado em contexto de interrupção. |
| **PSRAM** | RAM externa (8 MB no S3-N16R8), mais lenta que a SRAM interna. |
| **Setpoint** | Valor-alvo mais recente (ex.: throttle atual). O que importa em controle é o último valor, não o histórico. |
| **Failsafe** | Estado seguro assumido quando o controle é perdido. |
| **SPSC** | *Single-Producer / Single-Consumer* — padrão de fila/slot com um escritor e um leitor, seguro sem lock. |
| **Kconfig** | Sistema de configuração de build do ESP-IDF (menuconfig). |

---

## 1. Contexto e motivação

O repositório nasceu como **módulo TX de câmera**: OV2640 → JPEG → fragmenta → ESP-NOW → RX com display (V0 entregue e medido, ~24 fps).

Dois fatos motivam a virada:

1. **A câmera OV2640 foi destruída.** A parte de vídeo fica naturalmente em pausa — o que libera a bancada para trabalhar em tudo que **não** depende da câmera.
2. **Mudança de visão.** O ESP32-S3-CAM deixa de ser "firmware de câmera do drone" e passa a ser um **módulo cérebro+olhos+corpo reutilizável** do projeto maior: recebe **comandos de controle**, aciona um **corpo** (atuadores), e — quando houver câmera — transmite **vídeo**. Diferentes "corpos" de robô plugam no mesmo cérebro.

Esta spec cobre **a fatia arquitetural** que estabelece essas fronteiras. Corpo real, ESP-NOW de controle, co-processador de longo alcance e vídeo ficam como fatias seguintes já previstas na arquitetura.

---

## 2. Decisões fixadas (brainstorm + revisão do conselho)

| # | Decisão | Escolha |
|---|---|---|
| 1 | Papel do celular | Controle remoto — **depois removido** desta fase |
| 2 | "Hardware físico" que controla | O **módulo RX** ganha controles e comanda via **ESP-NOW** |
| 3 | Backends simultâneos? | **Não nesta fatia.** Só uma fonte ativa. Coexistência de *backends* (ESP-NOW + UART juntos) é **capacidade futura**; mesmo então, o cérebro mantém **uma fonte ativa por vez** — não há dois donos simultâneos. |
| 4 | Corpo da 1ª versão | **Nenhum atuador real** — `body_log` testável; foco em arquitetura |
| 5 | Alcance alvo | **Longo alcance (100 m – km)** → backend prioritário futuro é **co-processador RC (CRSF/ExpressLRS via UART)** |
| 6 | Celular/BLE | **Descartado** nesta fase |
| 7 | Agnosticismo | Cérebro **agnóstico ao mecanismo**, mas **ciente da identidade** (qual fonte, qual corpo) |
| 8 | Primitiva de controle | **Setpoint last-value** (não fluxo de eventos). Comando velho morre; sem `seq`, sem dedup, sem fila. |
| 9 | Failsafe | **Cérebro detecta** perda (timeout); **corpo define** o estado seguro (`body->safe()`). |
| 10 | 1ª fatia | **Mínima**: só `control_source_bench` prova o fluxo ponta-a-ponta; um corpo (`body_log`). |

### Princípio-guia

> **O cérebro é agnóstico ao MECANISMO (qual rádio, qual atuador), mas CIENTE da IDENTIDADE (qual fonte publicou o setpoint, qual corpo está plugado).**

Mecanismo (rádio/atuador) é detalhe de backend, trocável por deployment. Identidade é **dado de primeira classe** — mas nesta fatia ela só *existe e é logada*; a política que a consome (arbitragem, prioridade, telemetria por origem) chega quando existir a segunda fonte real (ver §12).

---

## 3. Objetivos e não-objetivos

### Objetivos (desta fatia)
- `control_bus` como **registrador de setpoint last-value por fonte**, agnóstico de transporte, com **identidade** (`src`) no comando.
- Interface de **corpo** plugável, com descriptor **versionado/serializável**, e **mapeamento comando→atuação dentro do corpo**.
- `brain_loop` que lê o setpoint da fonte ativa e aplica no corpo, com **failsafe por staleness** (cérebro detecta, corpo define o seguro).
- **Boot com câmera opcional** — o firmware sobe e opera controle sem OV2640.
- Uma fonte real de bancada (`control_source_bench`) que prova o fluxo ponta-a-ponta **sem segundo rádio**.
- Cobertura de testes host para a lógica pura (last-value, staleness, mixagem do corpo, estado seguro).

### Não-objetivos (fatias futuras / fora de escopo)
- ❌ **Arbitragem / prioridade / failover entre fontes** — só faz sentido com ≥2 fontes reais (§12).
- ❌ **`seq` / dedup / fila de eventos** — a primitiva é setpoint; comando velho morre por staleness.
- ❌ Controle por celular / BLE (descartado).
- ❌ Atuadores reais / segundo corpo (`body_diff2` etc.).
- ❌ `control_source_espnow` (RX→TX) — próxima fatia, junto com firmware do RX.
- ❌ `control_source_uart` / CRSF — **fora desta fatia inteira** (nem esqueleto); fatia futura.
- ❌ Vídeo de longo alcance e segundo destino de vídeo — pesquisa/backend futuro (§9).
- ❌ Detecção de corpo por assinatura de hardware — encaixe reservado; seleção por Kconfig agora.
- ❌ Telemetria de latência por origem, log de replay, criptografia, persistência de config em NVS.

---

## 4. Arquitetura

```
  RX (joystick) ──ESP-NOW──┐   [futuro]
  Co-proc RC ────UART/CRSF──┤   [futuro]
  Autonomia/IA ─────────────┤   [futuro — slot de fonte reservado]
                            │
  Bancada ───────timer──────┤► [control_source_*] ─► control_bus ─► brain_loop ─► [body_iface] ─► corpo
                            │   (publica SETPOINT      (registrador     │  (mapeia p/ corpo detectado)
                            │    c/ IDENTIDADE `src`)   last-value/fonte)└─► stale? ─► body->safe() (failsafe)
                            │
  OLHOS: câmera (opcional) ─┴─► [path atual câmera→ESP-NOW quando houver câmera; destino futuro: §9]
```

Quatro fronteiras limpas:

- **Nervos (control-in):** `control_source_*` **publica** seu setpoint mais recente no `control_bus`. Cada setpoint carrega a fonte (`src`).
- **Cérebro:** `brain_loop` — lê o setpoint da fonte ativa, aplica no corpo, detecta staleness.
- **Corpo (control-out):** `body_iface_t` — o corpo se descreve, traduz setpoint em atuação e **define o próprio estado seguro**.
- **Olhos (opcional):** `camera_pipeline` — condicional à presença de câmera.

---

## 5. Componentes

| Componente | Papel | Estado |
|---|---|---|
| `control_bus` | registrador de setpoint last-value por fonte + `control_command_t` + interface `control_source`. Núcleo lógica pura, tempo injetado. | **novo** |
| `control_source_bench` | backend de bancada: publica setpoints roteirizados por **timer** → bus | **novo** |
| `control_source_espnow` | backend: RX→TX via ESP-NOW | **futuro** |
| `control_source_uart` | backend: co-proc CRSF/ELRS | **futuro** |
| `body` | `body_iface_t` (init/apply/safe/describe) + `body_log` | **novo** |
| `camera_pipeline` | init **não-fatal** sem câmera; vídeo condicional | **alterado** |
| `app_main` | orquestrador: init → seleciona fonte → sobe corpo → `brain_loop` c/ failsafe; câmera só se presente | **reescrito** |
| `app_state` | ganha estado de sessão e de link de controle (fresco/stale) | **alterado** |
| `frag_codec`, `metrics`, `pair_store`, `link_transport` | mantidos; `pairing_ble` fica ocioso nesta fatia | **reaproveitados** |

---

## 6. Contratos (APIs)

### 6.1 Comando = setpoint, carrega a origem

```c
typedef enum {
    CTRL_SRC_NONE = 0,
    CTRL_SRC_BENCH,         // bancada (timer roteirizado)
    CTRL_SRC_ESPNOW_RX,     // módulo RX (futuro)
    CTRL_SRC_CRSF_UART,     // co-proc ELRS (futuro)
    CTRL_SRC_AUTONOMY,      // fonte embarcada / IA (futuro — slot reservado)
} control_source_id_t;

typedef struct {
    control_source_id_t src;   // QUEM publicou — identidade de primeira classe
    uint8_t   src_instance;    // instância (reservado p/ múltiplos do mesmo tipo — swarm futuro)
    int16_t   axis[4];         // SETPOINT normalizado -1000..+1000
                               //   ORDEM É CONTRATO: [0]=throttle [1]=steer [2]=aux1 [3]=aux2
    uint16_t  buttons;         // bitmask de botões
} control_command_t;
```

**`axis` — ordem é contrato, interpretação é do corpo.** A posição de cada eixo é fixa (throttle/steer/aux1/aux2); o *corpo* decide **quanto/como** usar (um corpo pode ignorar eixos que não tem — `describe()->n_axes`). Não há `seq` nem timestamp no comando: o bus carimba a chegada (§6.2). CRSF (16 canais 11-bit), quando existir, mapeia seus canais para esse vetor **no backend**.

### 6.2 `control_bus` — registrador de setpoint last-value

```c
void control_bus_init(void);

// Fonte publica seu setpoint mais recente (LAST-VALUE-WINS: substitui o anterior).
// Contrato SPSC: um publicador por fonte, um leitor (brain_loop). Sem lock.
void control_bus_publish(const control_command_t *cmd, uint32_t now_ms);

// Cérebro lê o setpoint da fonte ativa. Retorna false se STALE
// (sem setpoint dentro de timeout_ms) → dispara failsafe no chamador.
bool control_bus_read_active(control_command_t *out, uint32_t now_ms, uint32_t timeout_ms);

// Fonte que produziu o setpoint corrente (observabilidade/log).
control_source_id_t control_bus_active_source(void);
```

**Modelo:** um *slot* por fonte guardando `{cmd, last_update_ms}`. `publish` sobrescreve o slot (o valor velho **morre**, sem histórico). Nesta fatia há **uma** fonte ativa (`bench`); `read_active` devolve seu slot se fresco, senão `false`. Sem fila, sem `seq`, sem dedup, sem prioridade.

**Concorrência (segura por construção, não por teste):** o núcleo é **funções puras sobre um struct com `now_ms` injetado** — 100% testável em host. A integração FreeRTOS é uma **casca fina**: cada slot é escrito por uma única fonte e lido pelo `brain_loop` (SPSC), com publicação atômica (double-buffer + índice atômico) para dispensar lock. Os testes host **não** provam a concorrência da placa — a aceitação on-board cobre isso (§11).

### 6.3 Corpo — se descreve (versionado) e define o próprio seguro

```c
#define BODY_DESC_SCHEMA_VERSION 1

typedef enum { BODY_NONE = 0, BODY_LOG, BODY_DIFF2, BODY_SERVO_PANTILT } body_id_t;

typedef struct {
    uint8_t     schema_version;   // BODY_DESC_SCHEMA_VERSION — versionado p/ evolução
    body_id_t   id;
    const char *name;
    uint8_t     n_axes;           // quantos eixos o corpo consome
    uint16_t    caps;             // bitmask RESERVADO — bits definidos quando o 2º corpo existir
} body_descriptor_t;              // layout estável/serializável: RX pode receber e auto-configurar (futuro)

typedef struct {
    esp_err_t (*init)(void);
    void      (*apply)(const control_command_t *cmd);  // aplica setpoint fresco
    void      (*safe)(void);                            // ESTADO SEGURO definido pelo corpo (não um "0" cego)
    const body_descriptor_t* (*describe)(void);          // identidade + capacidades
} body_iface_t;

// Seleção do corpo ativo — compile-time (Kconfig) agora.
// Encaixe futuro: body_probe() lê assinatura de HW (resistor de ID / strap / EEPROM I2C).
const body_iface_t* body_active(void);
```

`body_log` (id `BODY_LOG`) calcula mixagem diferencial (`L = sat(throttle + steer)`, `R = sat(throttle − steer)`) e **emite por log UART** (e LED opcional); `safe()` → `L=R=0` (o estado seguro *deste* corpo) + log `SAFE`. O nome deixa claro que ele tem lógica real (não é um stub vazio) mas não move atuador físico.

> **Descriptor serializável** e **slot de fonte de autonomia** são as duas "portas" mantidas abertas de graça (custo ~zero hoje) para autonomia/override e auto-config de UI no futuro — sem construir nada disso agora.

### 6.4 Câmera opcional

```c
esp_err_t camera_pipeline_init(void);   // ESP_ERR_NOT_FOUND se sem sensor — NÃO aborta
bool      camera_pipeline_present(void);
```

`app_main` loga aviso e marca `app_state` como "sem olhos" em vez de `ESP_ERROR_CHECK`. Tasks de vídeo só sobem se `camera_pipeline_present()`.

---

## 7. Fluxo de execução

### 7.1 Boot

```
app_state_init + metrics_init + control_bus_init + nvs_flash_init
  │
  ├── fonte ativa via Kconfig  (default nesta fatia: CTRL_SRC_BENCH)
  ├── body_active()->init()                 ← body_log
  │
  ├── camera_pipeline_init()
  │      ├── presente  → sobe o path atual de vídeo (câmera→ESP-NOW)
  │      └── ausente   → LOGW "sem olhos", segue só com controle
  │
  ├── start da fonte (control_source_bench_start())
  └── xTaskCreatePinnedToCore(brain_loop, Core 1)
```

### 7.2 `brain_loop` (período `CONTROL_PERIOD_MS`, ~20 ms / 50 Hz)

```
now = now_ms()
if control_bus_read_active(&cmd, now, CONTROL_TIMEOUT_MS):
    body->apply(&cmd)                 // aplica setpoint fresco
    metrics/log: fonte ativa + L/R
else:
    body->safe()                      // FAILSAFE: cérebro DETECTA stale, corpo DEFINE o seguro
delay(CONTROL_PERIOD_MS)
```

`CONTROL_TIMEOUT_MS` default **300 ms é placeholder de bancada** — não é valor de veículo a km; será calibrado por corpo/rádio nas fatias reais. Quando o CRSF existir, ele carrega o **failsafe/link-quality nativo do rádio**, que o backend traduz em "parar de publicar / publicar marca de perda" — a staleness resolve sem inventar novo caminho.

---

## 8. Configuração (Kconfig)

```
menu "Módulo Cérebro"
  choice  FONTE ATIVA
      default CTRL_SRC_BENCH           # única selecionável nesta fatia
      # CTRL_SRC_ESPNOW_RX / CTRL_SRC_CRSF_UART: listadas como futuras
  int     CONTROL_TIMEOUT_MS   default 300   # placeholder de bancada
  int     CONTROL_PERIOD_MS    default 20
  choice  CORPO ATIVO          default BODY_LOG
endmenu
```

Seleção por compile-time casa com o padrão `#define` já usado (`RX_MAC_HARDCODED`). Strap/NVS ficam como encaixe reservado.

---

## 9. Realidade de longo alcance (registro, fora do escopo de implementação)

No alcance de km, **controle e vídeo são links separados** e o vídeo normalmente **não passa pelo ESP32**:

| Necessidade | Solução real a km | Passa no S3? |
|---|---|---|
| Controle | **ExpressLRS / TBS Crossfire** (CRSF por UART). ~5–15 ms. | Sim (co-proc → UART) |
| Vídeo analógico | FPV 5.8 GHz (VTX+câmera dedicados). Degrada suave. | **Não** — bypassa o MCU |
| Vídeo digital | DJI O3/O4, Walksnail, HDZero (air unit própria). | **Não** |
| Vídeo por LTE | Modem 4G (SIM7600) → servidor → app. Alcance = cobertura, ~300 ms. | Sim (modem no S3/co-proc) |

Vídeo JPEG por Wi-Fi/ESP-NOW **não chega a km**. A arquitetura acomoda isso: o cérebro (CRSF in → corpo out) é independente do caminho de vídeo. **Qual backend de vídeo/longo-alcance adotar fica para pesquisa futura.**

---

## 10. Testes

Seguindo o padrão `host_tests/` (Unity/ctest) — núcleo puro, tempo injetado:

| Suite | Cobre |
|---|---|
| `test_control_bus` | **last-value-wins** (publica 2×, lê o último); **staleness** (fresco vs. stale no limite do timeout → `read_active`=false); fonte ativa reportada corretamente |
| `test_body_log` | mixagem diferencial throttle+steer→L/R **com saturação** (casos de borda: ±full, soma > limite); estado seguro `safe()` → neutro |

Backends de rádio e câmera → validação só na placa. `control_source_bench` valida `brain_loop`+`body_log` na bancada sem segundo rádio; a **concorrência SPSC** slot↔brain_loop é verificada na aceitação on-board (não é testável em host).

---

## 11. Critérios de sucesso (desta fatia)

- [ ] Firmware **sobe e opera** sem câmera conectada (sem reboot/abort).
- [ ] `control_source_bench` publica setpoints que chegam ao `body_log` e produzem ação observável (**log UART** com fonte + L/R; LED opcional).
- [ ] Ao **cessar** as publicações por > `CONTROL_TIMEOUT_MS`, o corpo entra em **estado seguro** (`safe()` verificável no log).
- [ ] O setpoint aplicado expõe a **identidade da fonte** (`src`) no log.
- [ ] Publicar um setpoint novo **substitui** o anterior (last-value; sem acúmulo/atraso).
- [ ] Testes host `test_control_bus` e `test_body_log` passam no ctest.
- [ ] Aceitação on-board confirma que `publish` (contexto da fonte) e `read_active` (Core 1) **não corrompem** o slot (SPSC).
- [ ] Docs (`README`, `COMPONENTS.md`) reescritas do enquadramento "TX câmera" para "módulo cérebro+olhos+corpo".

---

## 12. Fatias seguintes (previstas na arquitetura)

1. `control_source_espnow` — caminho reverso RX→TX + firmware de controle no RX. **Segunda fonte real** — habilita:
2. **Arbitragem / prioridade / failover / desempate** entre fontes (agora com o que testar).
3. `control_source_uart` (CRSF) real + receptor ExpressLRS (alvo de longo alcance); backend traduz **failsafe/LQ nativo** do rádio.
4. `body_diff2` e demais corpos reais + detecção por assinatura de hardware (`body_probe`).
5. **Fonte de autonomia** (`CTRL_SRC_AUTONOMY`): IA embarcada vira mestre quando fresca; **override humano** = fonte de maior prioridade (sai de graça da arbitragem).
6. **Log de replay/event-stream** (caixa-preta + dataset de treino) — *separado* do caminho de controle.
7. Backend de vídeo de longo alcance (analógico bypass ou LTE) e auto-config de UI do RX a partir do `body_descriptor` serializado.
