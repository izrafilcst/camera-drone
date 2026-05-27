#include "pairing_ble.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <string.h>

static const char *TAG = "pairing_ble";

#define PAIRED_BIT  BIT0

// UUIDs do serviço de pareamento (custom 16-bit)
#define PAIR_SVC_UUID       0x1234
#define CHR_PIN_UUID        0x1235   // Write: 4 bytes (uint32 LE) — PIN do pareamento
#define CHR_RX_MAC_UUID     0x1236   // Write: 6 bytes — MAC do receptor (só após PIN ok)
#define CHR_TX_MAC_UUID     0x1237   // Read:  6 bytes — MAC deste transmissor

static uint32_t           s_pin;
static uint8_t            s_peer_mac[6];
static bool               s_pin_ok;
static bool               s_paired;
static EventGroupHandle_t s_eg;
static SemaphoreHandle_t  s_task_done;  // sinalizado quando ble_host_task encerra

// --- Callbacks GATT ---

static int pin_access_cb(uint16_t conn_h, uint16_t attr_h,
                         struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    if (OS_MBUF_PKTLEN(ctxt->om) != sizeof(uint32_t))
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;

    uint32_t pin_rcv = 0;
    os_mbuf_copydata(ctxt->om, 0, sizeof(uint32_t), &pin_rcv);

    if (pin_rcv != s_pin) {
        ESP_LOGW(TAG, "PIN incorreto recebido: %lu", (unsigned long)pin_rcv);
        s_pin_ok = false;
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    }
    ESP_LOGI(TAG, "PIN OK");
    s_pin_ok = true;
    return 0;
}

static int rx_mac_access_cb(uint16_t conn_h, uint16_t attr_h,
                             struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    if (!s_pin_ok) {
        ESP_LOGW(TAG, "Tentativa de escrita do MAC sem PIN verificado");
        return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    }
    if (OS_MBUF_PKTLEN(ctxt->om) != 6) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;

    os_mbuf_copydata(ctxt->om, 0, 6, s_peer_mac);
    s_paired = true;
    ESP_LOGI(TAG, "Pareado com RX %02x:%02x:%02x:%02x:%02x:%02x",
             s_peer_mac[0], s_peer_mac[1], s_peer_mac[2],
             s_peer_mac[3], s_peer_mac[4], s_peer_mac[5]);

    xEventGroupSetBits(s_eg, PAIRED_BIT);
    return 0;
}

static int tx_mac_access_cb(uint16_t conn_h, uint16_t attr_h,
                             struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint8_t own_mac[6];
    esp_read_mac(own_mac, ESP_MAC_WIFI_STA);
    os_mbuf_append(ctxt->om, own_mac, 6);
    return 0;
}

// --- Definição do serviço GATT ---

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(PAIR_SVC_UUID),
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid      = BLE_UUID16_DECLARE(CHR_PIN_UUID),
                .access_cb = pin_access_cb,
                .flags     = BLE_GATT_CHR_F_WRITE,
            },
            {
                .uuid      = BLE_UUID16_DECLARE(CHR_RX_MAC_UUID),
                .access_cb = rx_mac_access_cb,
                .flags     = BLE_GATT_CHR_F_WRITE,
            },
            {
                .uuid      = BLE_UUID16_DECLARE(CHR_TX_MAC_UUID),
                .access_cb = tx_mac_access_cb,
                .flags     = BLE_GATT_CHR_F_READ,
            },
            {0},
        },
    },
    {0},
};

// --- GAP ---

static int gap_event_cb(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                ESP_LOGI(TAG, "RX conectado (conn_handle=%d)", event->connect.conn_handle);
            } else {
                // Conexão falhou — re-anunciar
                ESP_LOGW(TAG, "Falha de conexão BLE (status=%d)", event->connect.status);
                ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER,
                                  &(struct ble_gap_adv_params){
                                      .conn_mode = BLE_GAP_CONN_MODE_UND,
                                      .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                  }, gap_event_cb, NULL);
            }
            break;
        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGI(TAG, "RX desconectado (reason=%d)", event->disconnect.reason);
            if (!s_paired) {
                // Re-anunciar até conseguir parear
                ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER,
                                  &(struct ble_gap_adv_params){
                                      .conn_mode = BLE_GAP_CONN_MODE_UND,
                                      .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                  }, gap_event_cb, NULL);
            }
            break;
        default:
            break;
    }
    return 0;
}

static void start_advertising(void)
{
    struct ble_hs_adv_fields fields = {0};
    fields.flags            = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name             = (const uint8_t *)"CAM-TX";
    fields.name_len         = 6;
    fields.name_is_complete = 1;
    ble_gap_adv_set_fields(&fields);

    struct ble_gap_adv_params adv = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
    };
    ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER, &adv, gap_event_cb, NULL);

    uint8_t own_mac[6];
    esp_read_mac(own_mac, ESP_MAC_WIFI_STA);
    ESP_LOGI(TAG, "Anunciando como 'CAM-TX' — PIN: %lu — TX MAC: %02x:%02x:%02x:%02x:%02x:%02x",
             (unsigned long)s_pin,
             own_mac[0], own_mac[1], own_mac[2],
             own_mac[3], own_mac[4], own_mac[5]);
}

static void ble_on_sync(void)   { start_advertising(); }
static void ble_on_reset(int r) { ESP_LOGW(TAG, "BLE controller reset: %d", r); }

static void ble_host_task(void *arg)
{
    nimble_port_run();            // bloqueia até nimble_port_stop()
    nimble_port_freertos_deinit();
    xSemaphoreGive(s_task_done);  // libera pairing_ble_stop()
}

// --- API pública ---

esp_err_t pairing_ble_start(uint32_t pin)
{
    s_pin      = pin;
    s_pin_ok   = false;
    s_paired   = false;
    s_eg        = xEventGroupCreate();
    s_task_done = xSemaphoreCreateBinary();

    ESP_ERROR_CHECK(nimble_port_init());

    ble_hs_cfg.sync_cb  = ble_on_sync;
    ble_hs_cfg.reset_cb = ble_on_reset;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("CAM-TX");
    ble_gatts_count_cfg(s_gatt_svcs);
    ble_gatts_add_svcs(s_gatt_svcs);

    nimble_port_freertos_init(ble_host_task);
    return ESP_OK;
}

esp_err_t pairing_ble_wait(uint8_t out_mac[6], uint32_t timeout_ms)
{
    EventBits_t bits = xEventGroupWaitBits(s_eg, PAIRED_BIT,
                                           pdFALSE, pdTRUE,
                                           pdMS_TO_TICKS(timeout_ms));
    if (!(bits & PAIRED_BIT)) return ESP_ERR_TIMEOUT;
    memcpy(out_mac, s_peer_mac, 6);
    return ESP_OK;
}

void pairing_ble_stop(void)
{
    ble_gap_adv_stop();
    nimble_port_stop();
    xSemaphoreTake(s_task_done, portMAX_DELAY);  // aguarda ble_host_task sair
    nimble_port_deinit();

    if (s_eg)        { vEventGroupDelete(s_eg);       s_eg        = NULL; }
    if (s_task_done) { vSemaphoreDelete(s_task_done); s_task_done = NULL; }
}
