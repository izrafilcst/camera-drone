#include "link_transport.h"
#include "frag_codec.h"
#include "metrics.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_now.h"
#include "esp_idf_version.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <string.h>

static const char *TAG = "link";
static uint8_t s_peer_mac[6];
static _Atomic uint8_t s_seq = 0;
static volatile bool s_initialized = false;

// ---------------------------------------------------------------------------
// Taxa PHY do ESP-NOW
//
// A doc oficial diz "The default ESP-NOW bit rate is 1 Mbps". Modelando o
// airtime 802.11 (docs/DIAG-video-24fps-espnow.md §3), um frame QVGA de ~10 kB
// fragmentado em 250 B custa ~131 ms a 1 Mbps — teto de ~7.6 fps. Ou seja: na
// taxa padrão, 24 fps é fisicamente impossível, e antes desta mudança a taxa
// efetiva simplesmente não estava declarada em lugar nenhum.
//
// Teto de fps por taxa (modelo, sem retransmissão nem tráfego concorrente):
//    1 Mbps DSSS ....... ~7.6 fps    <- padrão anterior, implícito
//    6 Mbps OFDM ....... ~42 fps     piso para 24 fps
//   24 Mbps OFDM ....... ~91 fps     <- escolhido: margem confortável
//   54 Mbps OFDM ...... ~114 fps     menor alcance
//
// TRADE-OFF DE ALCANCE: taxa alta encurta o alcance. A sensibilidade de
// recepção do ESP32-S3 vai de -97 dBm (1 Mbps) a -74 dBm (54 Mbps) — 23 dB de
// diferença, ~14x em distância no espaço livre. Se o objetivo virar alcance
// longo em vez de 24 fps, baixe esta taxa (ou vá para WIFI_PHY_MODE_LR) e
// aceite o teto de fps correspondente. Os dois objetivos não coexistem no
// mesmo rádio — ver docs/RADIO-LINK-OPTIONS.md.
#define LINK_TX_PHY_MODE   WIFI_PHY_MODE_11G
#define LINK_TX_PHY_RATE   WIFI_PHY_RATE_24M

// ---------------------------------------------------------------------------
// Send callback — a única fonte de verdade sobre ENTREGA.
//
// esp_now_send() é assíncrona: o valor de retorno diz apenas "aceito na fila do
// driver Wi-Fi", nunca "entregue". A confirmação de MAC (ACK do peer) só chega
// aqui. Sem este callback, METRIC_FRAGMENTS_SENT e METRIC_FRAMES_TX_OK medem
// produção do TX, não enlace — foi por isso que o "24 fps" do V0 nunca teve
// como ser validado no ar.
//
// A assinatura mudou no IDF v5.5 (const uint8_t* -> const esp_now_send_info_t*).
// ---------------------------------------------------------------------------
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
static void link_on_send(const esp_now_send_info_t *tx_info, esp_now_send_status_t status)
{
    (void)tx_info;
#else
static void link_on_send(const uint8_t *mac_addr, esp_now_send_status_t status)
{
    (void)mac_addr;
#endif
    metrics_inc((status == ESP_NOW_SEND_SUCCESS) ? METRIC_FRAGMENTS_ACKED
                                                 : METRIC_FRAGMENTS_LOST);
}

esp_err_t link_transport_init(const uint8_t peer_mac[6], uint8_t channel) {
    if (s_initialized) return ESP_OK;

    // Wi-Fi STA sem associar
    // Nota: nvs_flash_init e esp_event_loop_create_default devem ser
    // chamados pelo app_main antes deste ponto.
    wifi_init_config_t wc = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wc));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE));

    // ESP-NOW
    ESP_ERROR_CHECK(esp_now_init());
    ESP_ERROR_CHECK(esp_now_register_send_cb(link_on_send));

    memcpy(s_peer_mac, peer_mac, 6);
    esp_now_peer_info_t peer = {
        .channel = channel,
        .ifidx   = WIFI_IF_STA,
        .encrypt = false,     // V0: sem encriptação
    };
    memcpy(peer.peer_addr, s_peer_mac, 6);
    ESP_ERROR_CHECK(esp_now_add_peer(&peer));

    // Taxa explícita — precisa vir depois de esp_wifi_start() e esp_now_add_peer().
    // Sem isto o driver escolhe, e a taxa efetiva não fica registrada.
    esp_now_rate_config_t rate = {
        .phymode = LINK_TX_PHY_MODE,
        .rate    = LINK_TX_PHY_RATE,
        .ersu    = false,
        .dcm     = false,
    };
    esp_err_t rate_err = esp_now_set_peer_rate_config(s_peer_mac, &rate);
    if (rate_err != ESP_OK) {
        // Não é fatal: o enlace funciona na taxa padrão, só que mais devagar
        // e sem garantia de fps. Mas precisa aparecer no log.
        ESP_LOGW(TAG, "esp_now_set_peer_rate_config falhou: 0x%x "
                      "— taxa fica no padrao do driver (1 Mbps)", rate_err);
    }

    uint32_t espnow_ver = 0;
    if (esp_now_get_version(&espnow_ver) != ESP_OK) espnow_ver = 0;

    ESP_LOGI(TAG, "link pronto canal=%u peer=%02x:%02x:%02x:%02x:%02x:%02x "
                  "espnow_v%u rate=%s",
        channel, peer_mac[0], peer_mac[1], peer_mac[2],
        peer_mac[3], peer_mac[4], peer_mac[5],
        (unsigned)espnow_ver,
        (rate_err == ESP_OK) ? "24M OFDM" : "default");
    s_initialized = true;
    return ESP_OK;
}

esp_err_t link_transport_send_video_frame(
    uint16_t frame_id, const uint8_t *jpeg, size_t jpeg_len, uint32_t tx_ts_ms
) {
    if (!s_initialized) return ESP_ERR_INVALID_STATE;
    if (!jpeg || jpeg_len == 0) {
        metrics_inc(METRIC_FRAMES_TX_FAIL);
        return ESP_ERR_INVALID_ARG;
    }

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
            (uint8_t)atomic_fetch_add(&s_seq, 1)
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
