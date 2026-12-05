#pragma once
#include "host/ble_hs.h"

extern const ble_uuid128_t ota_uuid;
int ota_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctx, void *arg);
void ota_abort(void);
void ota_poll_reboot(void);
