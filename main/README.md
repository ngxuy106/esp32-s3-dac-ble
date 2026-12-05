# main (ESP32-S3 DAC Firmware)

## Overview
Core ESP-IDF v5.4.4 firmware package for the `esp32_s3_Dac` 4-channel waveform generator (`U1: ESP32-S3-WROOM-1`). Drives dual 12-bit SPI DAC channels (`CH1/CH2` via `U4 MCP4822` + `U5 MCP6002`), dual filtered LEDC PWM channels (`CH3/CH4`), `EC11` rotary encoder UI (`SW4`), `SSD1306` I2C OLED display (`J5` active bring-up / `J2` PCB target), APSTA Wi-Fi with an embedded control page, and authenticated BLE GATT + dual-slot OTA updates.

## Layout

- `connectivity/` chứa firmware Wi-Fi, trang web nhúng và BLE OTA.
- `controls/` chứa EC11 và OLED. Bo hiện dùng OLED SSD1306 0,96 inch, 128×64 qua J5 (IO7/IO16).
- `waveform/` chứa bộ phát tín hiệu CH1–CH4.
- `main.c` khởi động hệ thống và đăng ký BLE. `board_pins.h` tập trung cấu hình GPIO.

## Interface
- `board_pins.h`: Single source of truth for GPIO pin macros (`PIN_LED_STAT`, `PIN_BTN_BOOT`, `PIN_DAC_CS`, `PIN_DAC_SDI`, `PIN_DAC_SCK`, `PIN_DAC_LDAC`, `PIN_PWM_CH3`, `PIN_PWM_CH4`, `PIN_ENC_A/B/SW`, `PIN_KP1..8`, `PIN_EXP_IO7/16/17/18`) and OLED routing switch `BOARD_OLED_PORT_J5`.
- `main.c`: `app_main(void)` — initializes GPIO status LED, NVS flash, APSTA Wi-Fi, NimBLE GATT (`service_uuid` `fa9f1000-...`, `command_uuid` `fa9f1001-...`), encoder, 4-channel signal output, and async OLED task.
- `main.c` BLE channel characteristic `fa9f1003-bd45-4fb0-a0e1-6485586046d1` requires authenticated GATT read/write. Read returns 12 bytes: four `[frequency LE16, amplitude U8]` records for CH1–CH4. Write accepts five bytes `[0x53 ('S'), channel 0..3, frequency LE16, amplitude U8]`; valid changes are saved through `encoder_set_channel()` and applied via `signal_output_update()`.
- `connectivity/device_web.c` / `connectivity/device_ui.html`: one device-hosted control page for LAN and fallback AP. `/api/status` exposes the saved preferred SSID, current SSID and LAN IP, Wi-Fi phase and disconnect reason, uptime, running OTA partition, channel settings, and a 24-entry RAM change log. `POST /api/wifi` only saves a profile; `POST /api/wifi/connect` tries the preferred profile once on user request; `POST /api/wifi/disconnect` disconnects on user request. There is no automatic STA connection at boot, after save, or after link loss. `POST /api/channel` saves frequency and amplitude to NVS. Neither endpoint builds or flashes firmware.
- `waveform/signal_output.h` / `waveform/signal_output.c`:
  - `void signal_output_init(void)` — initializes 256-entry sine LUT, `SPI2_HOST` (`10 MHz` Mode 0), `LEDC` 8-bit (`312.5 kHz`), and allocates the `62.5 kHz` `GPTimer` ISR (`output_sample`) on **Core 1**.
  - `void signal_output_update(void)` — reads `encoder_output_value()` and atomically publishes packed `22-bit` phase step + `Q9` amplitude (`channel_control[]`).
  - `void signal_output_set_paused(bool paused)` — stops/restarts `GPTimer` safely during XIP Flash writes.
- `controls/encoder.h` / `controls/encoder.c`: `encoder_init()`, `encoder_poll()`, `encoder_view()`, `encoder_output_value()`, `encoder_set_channel()` — `1 ms` `esp_timer` quadrature + `30 ms` debounce / `500 ms` long-press state machine (`1..9999 Hz`, digit-based adjustment, `0..100%` amplitude, NVS namespace `"channel_ui"`). A mutex serializes web writes with EC11 reads and edits.
- `controls/oled_test.h` / `controls/oled_test.c`: `bool oled_test_init(void)`, `void oled_test_update(bool ble, bool wifi, encoder_view_t view)` — probes `0x3C/0x3D` (`J5` `GPIO7/16` when `BOARD_OLED_PORT_J5=1`, `J2` `GPIO8/9` when `0`) and flushes `128x64` (`0.96"`) frames in a dedicated Core 0 task (`oled_task`).
- `connectivity/ota_ble.h` / `connectivity/ota_ble.c`: `ota_uuid` (`fa9f1002-...`), `ota_access()`, `ota_abort()`, `ota_poll_reboot()` — sequential BLE OTA writer with SHA-256 verification and `1.5 s` deferred reboot.

## Invariants
- All GPIO assignments MUST come from `board_pins.h` and match `esp32_s3_Dac.kicad_pcb` (never reassign `GPIO19/20` Native USB or `GPIO35/36/37`).
- `output_sample()` (`IRAM_ATTR`) executes at `62.5 kHz` on **Core 1** using lock-free atomic reads, fixed-point shift math (zero runtime division), and `[0, 4095]` DAC clamping; it MUST NOT access Flash `.rodata` or call blocking OS primitives.
- `ota_access()` MUST pause `signal_output` (`signal_output_set_paused(true)`) before `esp_ota_begin` and resume via `ota_abort()` on failure/disconnect to prevent XIP Flash Cache disabled contention.
- `oled_test_update()` MUST never block `app_main()`; all I2C transfers run asynchronously in `oled_task` with error backoff.
- `ota_uuid`, GATT service UUIDs, and `partitions.csv` layout MUST remain backward-compatible for BLE OTA recovery.

## Side Effects
- Configures `GPIO1`, `GPIO4..6`, `GPIO10..14`, `GPIO21`, and `GPIO7/16` (or `GPIO8/9`) plus `SPI2`, `LEDC_TIMER_0`, `GPTimer`, and `I2C_NUM_0`.
- Reads/writes NVS namespaces `"channel_ui"`, `"wifi_places"`, and `"ble_policy"`, and writes inactive OTA flash partition (`ota_0`/`ota_1`) during BLE OTA.
- Broadcasts Wi-Fi SoftAP `ESP32-S3-DAC` (`192.168.4.1`) while connecting to saved LAN networks, and BLE advertising with passkey pairing.

## First setup and current limits
- After flashing, connect a phone to the board AP, then open `http://192.168.4.1/`. Save a local 2.4 GHz network, then press **Kết nối mạng đã lưu** when desired. The page shows the active SSID and LAN IP only after connection. **Ngắt kết nối** stops the station while the fallback AP remains available.
- The fallback AP still uses the development password configured in `connectivity/device_web.c`. The device control API has no per-user login and Wi-Fi profiles are currently stored in ordinary NVS. Do not expose this firmware to an untrusted network; device-specific access control and encrypted storage remain work for a production release.
- The waveform preview is calculated from reported settings; it is not an ADC measurement of the physical output. Build/flash remains in the laptop-only dashboard at `127.0.0.1:8765`.

## Verification
- Run: `.\Build-FlashBLE.ps1 -BuildOnly` (from repository root)
