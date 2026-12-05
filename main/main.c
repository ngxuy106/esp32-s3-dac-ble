#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "board_pins.h"
#include "ota_ble.h"
#include "oled_test.h"
#include "encoder.h"
#include "signal_output.h"
#include "device_web.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "host/ble_store.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#define DEVICE_NAME "ESP32-S3-DAC" // pass wifi: 
#define STATUS_LED PIN_LED_STAT
#define BLE_TEST_PASSKEY 1122

void ble_store_config_init(void);

static const char *TAG = "connectivity";
static atomic_bool ble_connected;
static uint8_t own_addr_type;
static const char *ble_reply = "Send PING as UTF-8";

static const ble_uuid128_t service_uuid = BLE_UUID128_INIT(
    0xd1, 0x46, 0x60, 0x58, 0x85, 0x64, 0xe1, 0xa0,
    0xb0, 0x4f, 0x45, 0xbd, 0x00, 0x10, 0x9f, 0xfa);
static const ble_uuid128_t command_uuid = BLE_UUID128_INIT(
    0xd1, 0x46, 0x60, 0x58, 0x85, 0x64, 0xe1, 0xa0,
    0xb0, 0x4f, 0x45, 0xbd, 0x01, 0x10, 0x9f, 0xfa);
static const ble_uuid128_t channels_uuid = BLE_UUID128_INIT(
    0xd1, 0x46, 0x60, 0x58, 0x85, 0x64, 0xe1, 0xa0,
    0xb0, 0x4f, 0x45, 0xbd, 0x03, 0x10, 0x9f, 0xfa);

static unsigned wifi_station_count(void)
{
    wifi_sta_list_t stations;
    return esp_wifi_ap_get_sta_list(&stations) == ESP_OK ? stations.num : 0;
}

static int gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctx, void *arg)
{
    if (ctx->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        return os_mbuf_append(ctx->om, ble_reply, strlen(ble_reply)) == 0
               ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }

    char command[4];
    if (OS_MBUF_PKTLEN(ctx->om) != sizeof(command)) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (os_mbuf_copydata(ctx->om, 0, sizeof(command), command) != 0 ||
        memcmp(command, "PING", sizeof(command)) != 0) {
        return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    }
    ble_reply = "PONG";
    ESP_LOGI(TAG, "BLE command: PING");
    return 0;
}

// 12-byte read: four [frequency LE16, amplitude U8] records.
// 5-byte write: ['S', channel U8, frequency LE16, amplitude U8].
static int channels_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctx, void *arg)
{
    if (ctx->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t snapshot[CHANNEL_COUNT * 3];
        for (int i = 0; i < CHANNEL_COUNT; ++i) {
            const int frequency = encoder_output_value(i, FREQUENCY);
            snapshot[i * 3] = frequency & 0xff;
            snapshot[i * 3 + 1] = (frequency >> 8) & 0xff;
            snapshot[i * 3 + 2] = encoder_output_value(i, AMPLITUDE);
        }
        return os_mbuf_append(ctx->om, snapshot, sizeof(snapshot)) == 0
               ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    uint8_t payload[5];
    if (OS_MBUF_PKTLEN(ctx->om) != sizeof(payload) ||
        os_mbuf_copydata(ctx->om, 0, sizeof(payload), payload) != 0)
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    const int channel = payload[1];
    const int frequency = payload[2] | (payload[3] << 8);
    const int amplitude = payload[4];
    if (payload[0] != 'S' || channel >= CHANNEL_COUNT ||
        frequency < MIN_FREQUENCY_HZ || frequency > MAX_FREQUENCY_HZ ||
        frequency % FREQUENCY_STEP_HZ != 0 || amplitude > 100)
        return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    const int previous_frequency = encoder_output_value(channel, FREQUENCY);
    const int previous_amplitude = encoder_output_value(channel, AMPLITUDE);
    if (!encoder_set_channel(channel, frequency, amplitude))
        return BLE_ATT_ERR_UNLIKELY;
    signal_output_update();
    if (previous_frequency != frequency || previous_amplitude != amplitude)
        device_web_record_channel(channel, frequency, amplitude, "BLE");
    return 0;
}

static const struct ble_gatt_chr_def characteristics[] = {
    {
        .uuid = &command_uuid.u,
        .access_cb = gatt_access,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                 BLE_GATT_CHR_F_READ_AUTHEN | BLE_GATT_CHR_F_WRITE_AUTHEN,
    },
    {
        .uuid = &channels_uuid.u,
        .access_cb = channels_access,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                 BLE_GATT_CHR_F_READ_AUTHEN | BLE_GATT_CHR_F_WRITE_AUTHEN,
    },
    {.uuid = &ota_uuid.u, .access_cb = ota_access,
     .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
              BLE_GATT_CHR_F_READ_AUTHEN | BLE_GATT_CHR_F_WRITE_AUTHEN},
    {0}
};
static const struct ble_gatt_svc_def services[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &service_uuid.u,
     .characteristics = characteristics},
    {0}
};

static void advertise(void);

static int gap_event(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            ble_reply = "Send PING as UTF-8";
            // Allow up to CONFIG_BT_NIMBLE_MAX_BONDS peers (e.g. Windows + iPhone);
            // every unbonded peer must still pass MITM PIN (BLE_TEST_PASSKEY) to read/write.
            ble_addr_t peers[CONFIG_BT_NIMBLE_MAX_BONDS];
            int count = 0;
            struct ble_gap_conn_desc desc;
            uint16_t handle = event->connect.conn_handle;
            if (ble_gap_conn_find(handle, &desc) != 0) {
                ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
                break;
            }
            bool is_bonded = false;
            if (ble_store_util_bonded_peers(peers, &count, CONFIG_BT_NIMBLE_MAX_BONDS) == 0) {
                for (int i = 0; i < count; ++i) {
                    if (ble_addr_cmp(&peers[i], &desc.peer_id_addr) == 0) {
                        is_bonded = true;
                        break;
                    }
                }
            }
            // Let unbonded peers (Windows WinRT or iOS Bluefy) start PIN pairing on demand.
            if (!is_bonded) break;
            int rc = ble_gap_security_initiate(handle);
            if (rc != 0 && rc != BLE_HS_EALREADY) {
                ESP_LOGW(TAG, "Could not start BLE pairing: %d", rc);
                ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
            }
        } else {
            advertise();
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    }
    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        const uint16_t handle = event->passkey.conn_handle;
        struct ble_sm_io io = {
            .action = BLE_SM_IOACT_DISP,
            .passkey = BLE_TEST_PASSKEY,
        };
        if (event->passkey.params.action != io.action ||
            ble_sm_inject_io(handle, &io) != 0) {
            ESP_LOGW(TAG, "BLE passkey exchange failed");
            ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
        }
        break;
    }
    case BLE_GAP_EVENT_ENC_CHANGE: {
        const uint16_t handle = event->enc_change.conn_handle;
        struct ble_gap_conn_desc connection;
        const bool authenticated = event->enc_change.status == 0 &&
            ble_gap_conn_find(handle, &connection) == 0 &&
            connection.sec_state.encrypted && connection.sec_state.authenticated;
        atomic_store(&ble_connected, authenticated);
        if (authenticated) {
            ESP_LOGI(TAG, "BLE paired and authenticated");
        } else {
            ESP_LOGW(TAG, "BLE authentication failed");
            ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
        }
        break;
    }
    case BLE_GAP_EVENT_DISCONNECT:
        ota_abort();
        atomic_store(&ble_connected, false);
        ESP_LOGI(TAG, "BLE disconnected");
        advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    default:
        break;
    }
    return 0;
}

static void advertise(void)
{
    struct ble_hs_adv_fields fields = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .name = (const uint8_t *)DEVICE_NAME,
        .name_len = sizeof(DEVICE_NAME) - 1,
        .name_is_complete = 1,
    };
    struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
    };
    int rc = ble_gap_adv_set_fields(&fields);
    if (rc == 0) {
        rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "BLE advertising failed: %d", rc);
    } else {
        ESP_LOGI(TAG, "BLE advertising as %s", DEVICE_NAME);
    }
}

static void ble_sync(void)
{
    // Retire bonds created with the previous development PIN once.
    nvs_handle_t settings;
    ESP_ERROR_CHECK(nvs_open("ble_policy", NVS_READWRITE, &settings));
    uint8_t version = 0;
    esp_err_t err = nvs_get_u8(settings, "version", &version);
    if (err != ESP_ERR_NVS_NOT_FOUND) ESP_ERROR_CHECK(err);
    if (version < 1) {
        ESP_ERROR_CHECK(ble_store_clear());
        ESP_ERROR_CHECK(nvs_set_u8(settings, "version", 1));
        ESP_ERROR_CHECK(nvs_commit(settings));
    }
    nvs_close(settings);
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &own_addr_type);
    }
    if (rc == 0) {
        advertise();
    } else {
        ESP_LOGE(TAG, "BLE address setup failed: %d", rc);
    }
}

static void ble_reset(int reason)
{
    ota_abort();
    atomic_store(&ble_connected, false);
    ESP_LOGW(TAG, "BLE host reset: %d", reason);
}

static void ble_host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void start_ble(void)
{
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = ble_sync;
    ble_hs_cfg.reset_cb = ble_reset;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = ble_hs_cfg.sm_our_key_dist;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_store_config_init();
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_svc_gap_device_name_set(DEVICE_NAME) != 0 ||
        ble_gatts_count_cfg(services) != 0 || ble_gatts_add_svcs(services) != 0) {
        ESP_LOGE(TAG, "BLE GATT initialization failed");
        return;
    }
    nimble_port_freertos_init(ble_host_task);
}

void app_main(void)
{
    ESP_ERROR_CHECK(gpio_reset_pin(STATUS_LED));
    ESP_ERROR_CHECK(gpio_set_direction(STATUS_LED, GPIO_MODE_OUTPUT));
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);
    encoder_init();
    oled_test_init();
    signal_output_update();
    signal_output_init();
    device_web_start(&ble_connected);
    start_ble();

    unsigned previous_stations = 0;
    for (;;) {
        ota_poll_reboot();
        const bool ble = atomic_load(&ble_connected);
        const unsigned stations = wifi_station_count();
        const bool wifi = stations > 0 || device_web_station_connected();
        encoder_poll();
        signal_output_update();
        oled_test_update(ble, wifi, encoder_view());
        if (stations != previous_stations) {
            ESP_LOGI(TAG, "Wi-Fi clients: %u", stations);
            previous_stations = stations;
        }

        // Use RTOS time so status patterns do not depend on the UI poll rate.
        const TickType_t ticks = xTaskGetTickCount();
        const bool led = ble && wifi ? true : ble ? ticks % pdMS_TO_TICKS(200) < pdMS_TO_TICKS(100)
                                      : wifi && ticks % pdMS_TO_TICKS(1000) < pdMS_TO_TICKS(500);
        gpio_set_level(STATUS_LED, led);
        vTaskDelay(1);
    }
}




