#include <stdatomic.h>
#include <string.h>
#include "ota_ble.h"
#include "signal_output.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

const ble_uuid128_t ota_uuid = BLE_UUID128_INIT(
    0xd1, 0x46, 0x60, 0x58, 0x85, 0x64, 0xe1, 0xa0,
    0xb0, 0x4f, 0x45, 0xbd, 0x02, 0x10, 0x9f, 0xfa);

static const esp_partition_t *target;
static esp_ota_handle_t handle;
static uint32_t total, written;
static atomic_bool reboot;
static uint8_t running_digest[32];
static bool running_digest_ready;
static uint8_t packet[512];

void ota_abort(void)
{
    if (target) {
        esp_ota_abort(handle);
        target = NULL;
    }
    if (!atomic_load(&reboot)) {
        signal_output_set_paused(false);
    }
}

void ota_poll_reboot(void)
{
    if (atomic_load(&reboot)) {
        vTaskDelay(pdMS_TO_TICKS(1500));
        esp_restart();
    }
}

int ota_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctx, void *arg)
{
    if (ctx->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        if (!running_digest_ready) {
            if (esp_partition_get_sha256(esp_ota_get_running_partition(), running_digest) != ESP_OK)
                return BLE_ATT_ERR_UNLIKELY;
            running_digest_ready = true;
        }
        return os_mbuf_append(ctx->om, running_digest, sizeof(running_digest))
               ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }

    unsigned len = OS_MBUF_PKTLEN(ctx->om);
    if (!len || len > sizeof(packet) || os_mbuf_copydata(ctx->om, 0, len, packet))
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (atomic_load(&reboot)) return BLE_ATT_ERR_UNLIKELY;

    switch (packet[0]) {
    case 1: { // BEGIN + little-endian image length
        if (len != 5) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        ota_abort();
        const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
        memcpy(&total, packet + 1, 4);
        if (!next || !total || total > next->size) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
        // Pause high-rate signal ISR during XIP Flash writes to prevent cache-disabled contention.
        signal_output_set_paused(true);
        if (esp_ota_begin(next, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) {
            signal_output_set_paused(false);
            return BLE_ATT_ERR_UNLIKELY;
        }
        target = next;
        written = 0;
        return 0;
    }
    case 2: // DATA, acknowledged in order
        if (!target || len < 2 || len - 1 > total - written)
            return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
        if (esp_ota_write(handle, packet + 1, len - 1) != ESP_OK) {
            ota_abort();
            return BLE_ATT_ERR_UNLIKELY;
        }
        written += len - 1;
        return 0;
    case 3: { // COMMIT + expected ESP image digest
        if (!target || written != total || len != 33) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
        const esp_partition_t *finished = target;
        target = NULL;
        uint8_t digest[32];
        if (esp_ota_end(handle) != ESP_OK ||
            esp_partition_get_sha256(finished, digest) != ESP_OK ||
            memcmp(digest, packet + 1, 32) ||
            esp_ota_set_boot_partition(finished) != ESP_OK) {
            signal_output_set_paused(false);
            return BLE_ATT_ERR_UNLIKELY;
        }
        atomic_store(&reboot, true);
        return 0;
    }
    default:
        return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    }
}
