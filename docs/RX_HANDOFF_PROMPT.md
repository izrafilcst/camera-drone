# Prompt de Handoff — Módulo RX (Display)

> Cole o bloco abaixo numa nova sessão de desenvolvimento do **módulo receptor**.
> Ele descreve exatamente como o **módulo TX (transmissor)** já implementado se comporta,
> para que o RX seja construído 100% compatível.

---

## PROMPT (copie a partir daqui)

Você vai desenvolver o **módulo RECEPTOR (RX)** de um sistema de vídeo sem fio para robô.
O módulo TRANSMISSOR (TX) já está pronto, gravado e testado. Sua tarefa é construir o RX
que **pareia com o TX via BLE** e depois **recebe vídeo via ESP-NOW**, exibindo num display
TFT 320×240.

Você DEVE ser compatível com o protocolo do TX descrito abaixo. Não altere o protocolo —
ele já está rodando em hardware.

### Hardware do RX (alvo)
- ESP32 ou ESP32-S3 com display TFT 320×240 (ILI9341 ou ST7789, SPI)
- Mesma família Wi-Fi/BLE do TX

### Hardware do TX (referência, já pronto)
- ESP32-S3-N16R8 + câmera OV2640
- Captura JPEG QVGA (320×240), qualidade ~16, ~10 KB/frame
- TX MAC (Wi-Fi STA): obtido no boot do TX via log (ex.: `98:a3:16:f5:2c:94`)
- Framework: ESP-IDF v5.5.3

---

### FASE 1 — Pareamento BLE (RX é o CENTRAL/client)

No boot, o TX que ainda não foi pareado faz advertising BLE como peripheral.
O RX deve fazer o papel de **central**: escanear, conectar e completar o handshake.

**O TX anuncia:**
- Nome: `CAM-TX`
- Serviço GATT primário UUID: `0x1234`

**Characteristics do serviço `0x1234`:**

| UUID | Propriedade | Quem escreve/lê | Conteúdo |
|------|-------------|-----------------|----------|
| `0x1235` | Write | RX → TX | PIN: `uint32_t` **little-endian** (4 bytes) |
| `0x1236` | Write | RX → TX | MAC do RX: 6 bytes (só aceito após PIN correto) |
| `0x1237` | Read  | RX ← TX | MAC do TX: 6 bytes |

**Sequência que o RX deve executar:**
1. Scan BLE, achar device com nome `CAM-TX`
2. Conectar
3. Descobrir serviço `0x1234` e suas 3 characteristics
4. **Escrever o PIN** em `0x1235` como uint32 LE. PIN padrão de teste: **1234**
   (em bytes LE: `D2 04 00 00`)
   - Se o PIN estiver errado, o TX retorna erro de escrita (`BLE_ATT_ERR_WRITE_NOT_PERMITTED`)
5. **Ler `0x1237`** para obter o MAC do TX (6 bytes) — guarde-o, é o peer ESP-NOW
6. **Escrever seu próprio MAC** (6 bytes, Wi-Fi STA do RX) em `0x1236`
   - Se você não escreveu o PIN antes, o TX rejeita com `BLE_ATT_ERR_INSUFFICIENT_AUTHEN`
7. Após a escrita do MAC bem-sucedida, o TX:
   - Salva o MAC do RX em NVS
   - **Desconecta o BLE e desliga o stack** (libera memória para Wi-Fi)
   - Inicializa Wi-Fi STA (sem associar) no canal 6 + ESP-NOW
   - Começa a transmitir vídeo

O RX deve igualmente **salvar o MAC do TX em NVS** e, nos próximos boots, pular o
pareamento indo direto para o modo de recepção ESP-NOW.

> Para obter o MAC Wi-Fi STA do próprio RX: `esp_read_mac(mac, ESP_MAC_WIFI_STA)`.

---

### FASE 2 — Recepção de vídeo via ESP-NOW

Após o pareamento, o TX envia o vídeo. O RX precisa:

1. Inicializar **Wi-Fi em modo STA sem associar a nenhum AP**, fixando o **canal 6**
   (mesmo canal do TX — crítico, senão não recebe nada)
2. Inicializar **ESP-NOW**
3. Adicionar o TX (MAC lido na Fase 1) como peer
4. Registrar callback de recepção (`esp_now_register_recv_cb`)
5. Reassemblar os fragmentos em frames JPEG completos
6. Decodificar JPEG → desenhar no display 320×240

**Não há ACK nem retransmissão (fire-and-forget).** O RX deve tolerar perda de fragmentos.

---

### FORMATO DO PACOTE ESP-NOW (wire protocol)

Cada pacote ESP-NOW tem no máximo **250 bytes**. Layout (todos os campos multi-byte
são **little-endian**):

```
Offset  Tamanho  Campo          Descrição
------  -------  -----          ---------
0       1        type           Sempre 0x10 (MSG_VIDEO_FRAG)
1       1        seq            Sequência da camada ESP-NOW (uint8, dá wrap em 255→0)
2       2        frame_id       ID do frame (uint16, incrementa por frame, dá wrap)
4       1        frag_idx       Índice deste fragmento dentro do frame (0..frag_total-1)
5       1        frag_total     Total de fragmentos deste frame
6       2        jpeg_size      Tamanho TOTAL do JPEG do frame (uint16)
8       2        payload_len    Bytes de JPEG NESTE fragmento (uint16 LE)
--- SE frag_idx == 0: ---
10      4        tx_emission_ms Timestamp de emissão em ms (uint32) — para medir latência
14      N        jpeg_data      payload_len bytes de JPEG (N ≤ 236 no frag 0)
--- SE frag_idx > 0: ---
10      N        jpeg_data      payload_len bytes de JPEG (N ≤ 240 nos demais frags)
```

> ⚠ **Correção 2026-08-22 — esta tabela estava errada.** `payload_len` era descrito
> como **1 byte**, colocando `jpeg_data` em 9/13. O TX sempre escreveu **2 bytes**
> (`frag_codec.c` usa `write_u16_le`, e `frag_codec.h` declara
> `VIDEO_FRAG_HDR_BYTES == 8`), então os dados começam em **10/14**.
>
> A tabela também contradizia o próprio resumo abaixo, que já dizia 8 bytes — e só
> 8 fecha com os limites 236/240 (`2+8+4+236 = 250` e `2+8+240 = 250`; com 7 daria 249).
>
> O RX implementou a tabela e o resultado foi **100 % dos bytes de todo frame
> corrompidos** (um `0x00` injetado a cada fragmento, o último byte perdido) mais
> `tx_emission_ms` lido 256× maior. Nenhum teste pegou: cada lado testava contra a
> própria definição. Detalhes: `docs/DIAG-video-24fps-espnow.md` §1.
>
> **A verdade de campo é o código do TX**, não este documento. Ao mudar o protocolo,
> mude `frag_codec.c` primeiro e derive este texto dele.

**Resumo dos limites:**
- Header ESP-NOW: 2 bytes (type + seq)
- Header de vídeo: 8 bytes (frame_id, frag_idx, frag_total, jpeg_size, payload_len)
- Extra só no frag 0: 4 bytes (tx_emission_ms)
- Dados JPEG por pacote: **≤ 236 bytes no frag 0**, **≤ 240 bytes nos demais**
- Máximo de fragmentos por frame: **64** (frames maiores são descartados pelo TX)

---

### ALGORITMO DE REASSEMBLY (sugerido)

```c
// Buffer por frame_id em andamento
typedef struct {
    uint16_t frame_id;
    uint16_t jpeg_size;
    uint8_t  frag_total;
    uint8_t  frags_received;       // contador
    bool     got[64];              // quais frags chegaram
    uint8_t  buf[MAX_JPEG];        // ~14 KB é seguro p/ QVGA q16
    uint32_t tx_emission_ms;
} frame_assembly_t;

// No callback de recepção:
// 1. Validar type == 0x10 e tamanho mínimo
// 2. Ler frame_id. Se for diferente do frame em montagem:
//    - descartar o frame antigo incompleto (frame novo começou)
//    - resetar o buffer para o novo frame_id
// 3. Calcular offset de escrita no buf:
//    - frag 0: offset = 0,         dados começam em payload[14], copia payload_len
//    - frag N: offset = 236 + (N-1)*240,  dados começam em payload[10]
//    (o frag 0 carrega 236 bytes; cada frag seguinte carrega até 240)
// 4. memcpy(buf + offset, dados, payload_len); marcar got[frag_idx]=true; frags_received++
// 5. Quando frags_received == frag_total:
//    - frame completo → decodificar JPEG (buf, jpeg_size) → desenhar no display
//    - latência ≈ (agora_ms - tx_emission_ms), se relógios sincronizados
```

> Atenção ao cálculo de offset: o frag 0 ocupa 236 bytes; portanto o frag 1 começa
> no offset 236, o frag 2 em 236+240, e assim por diante:
> `offset(N) = (N == 0) ? 0 : 236 + (N-1)*240`.

---

### CONSTANTES (espelhe estas no RX)

```c
#define ESPNOW_PAYLOAD_MAX   250
#define MSG_VIDEO_FRAG       0x10
#define FRAG_DATA_MAX_0      236   // bytes JPEG no frag 0
#define FRAG_DATA_MAX_N      240   // bytes JPEG nos demais
#define MAX_FRAGS_PER_FRAME   64
#define WIFI_CHANNEL           6
#define PAIRING_PIN         1234
#define BLE_DEVICE_NAME   "CAM-TX"
#define PAIR_SVC_UUID     0x1234
#define CHR_PIN_UUID      0x1235
#define CHR_RX_MAC_UUID   0x1236
#define CHR_TX_MAC_UUID   0x1237
```

---

### CRITÉRIOS DE SUCESSO DO RX

- [ ] Pareia com `CAM-TX` via BLE escrevendo PIN + MAC, e lê o MAC do TX
- [ ] Persiste o MAC do TX em NVS; boots seguintes pulam o pareamento
- [ ] Recebe fragmentos ESP-NOW no canal 6 sem associar a AP
- [ ] Reassembla frames JPEG corretamente (tolerando perda)
- [ ] Decodifica e exibe a 320×240 no display
- [ ] Alvo: ~24 fps, latência percebida < 100 ms
- [ ] (Opcional, Plano 2) envia telemetria de volta (drop/jitter) ao TX via ESP-NOW

### O QUE NÃO EXISTE AINDA (não dependa disso)
- Criptografia ESP-NOW (PMK/LMK) — TX está sem; adicione só quando o TX adicionar
- Canal de telemetria RX→TX — previsto para o Plano 2, ainda não implementado no TX
- Joystick/comandos RX→TX — previsto, ainda não implementado

---

### COMO TESTAR SEM O DISPLAY (validação incremental sugerida)

1. **Só recepção ESP-NOW**: imprima no log `frame_id`, `frag_idx/frag_total`,
   `jpeg_size`, e conte % de frames completos vs. parciais
2. **Reassembly**: valide que frames completos têm exatamente `jpeg_size` bytes e
   começam com magic JPEG `FF D8` e terminam com `FF D9`
3. **Decode**: rode o JPEG por um decoder (tjpgd / esp_jpeg) e cheque dimensões 320×240
4. **Display**: por fim, desenhe o framebuffer decodificado

---

(fim do prompt)
