# ESP32-S3 4-Channel DAC & Function Generator (`esp32_s3_Dac`)

## 🌐 Mở Web Điều Khiển Qua BLE (Cho Người Dùng)
👉 **Truy cập trực tiếp:** **[https://ngxuy106.github.io/esp32-s3-dac-ble/](https://ngxuy106.github.io/esp32-s3-dac-ble/)**

1. Cấp nguồn cho mạch **`ESP32-S3-DAC`** (qua USB-C `J1` hoặc nguồn ngoài `J3`).
2. Mở link trên bằng **Chrome / Edge** (Windows, Mac, Android) hoặc **Bluefy** (iPhone).
3. Bấm **Kết nối BLE** → chọn **`ESP32-S3-DAC`** → nhập mã ghép đôi lần đầu **`001122`** → chỉnh tần số (`1–9999 Hz`) và biên độ (`0–100%`) cho 4 kênh `CH1–CH4`.

*(Trên máy tính chưa cài ESP-IDF: cắm cáp USB-C, mở link trên bằng Chrome/Edge và bấm **Nạp Firmware qua USB** để nạp trực tiếp không cần cài công cụ. Trên máy đã cài ESP-IDF: chạy `Nap-Firmware.cmd` để tự quét cổng COM và build/nạp, hoặc `Mo-Dashboard.cmd` để mở Dashboard `127.0.0.1:8765`.)*

---

## System Overview
ESP-IDF v5.4.4 firmware, device-hosted Wi-Fi control page, PC localhost administration dashboard, BLE OTA tooling, and unified hardware/firmware Knowledge Graph repository for the **`esp32_s3_Dac` v1.0** 4-channel waveform generator (`ESP32-S3-WROOM-1` + `MCP4822` 12-bit Dual SPI DAC + `MCP6002` Sallen-Key LPF + dual filtered LEDC PWM).

```mermaid
flowchart LR
    classDef fw fill:#1e293b,stroke:#38bdf8,stroke-width:2px,color:#f1f5f9
    classDef pc fill:#143324,stroke:#10b981,stroke-width:2px,color:#d1fae5
    classDef hw fill:#332a15,stroke:#f59e0b,stroke-width:2px,color:#fef3c7

    PC["PC Dashboard / tools/ble_ota.py<br/>(WinRT + Bleak)"]:::pc <-- "BLE GATT / OTA + Wi-Fi" --> FW["main/ Firmware<br/>(Core 0 Comms + Core 1 62.5kHz ISR)"]:::fw
    FW -- "SPI2 10MHz + LEDC 312.5kHz" --> HW["esp32_s3_Dac PCB<br/>(U4 MCP4822, U5 MCP6002, J4, J6)"]:::hw
```

## Local Interface & Invariants
- `Build-FlashBLE.ps1`: Builds via ESP-IDF v5.4.4 (`C:\Espressif\tools\Microsoft.v5.4.4.PowerShell_profile.ps1`), validates `build/esp32s3_connectivity.bin` with `tools/ble_ota.py --check`, and optionally flashes over BLE (`-BuildOnly` skips flashing).
- `tools/ble_ota.py`: `read_image()`, `find_board()`, `pair_windows()`, `run()` — streams SHA-256 checked ESP32-S3 application binaries to GATT characteristic `fa9f1002-bd45-4fb0-a0e1-6485586046d1`, reading `BLE_TEST_PASSKEY` from `main/main.c`.
- `build_system_graph.py` → `tools/system_graph.py` — builds the unified Hardware (KiCad `.kicad_pcb` + `Obidian_emhuy\ESP32_S3_DAC\*.md`) + Firmware Graphify graph in `graphify-out/system/graphify-out/graph.json` and exports to `Obidian_emhuy\Graphify\ESP32S3_Connectivity_System\`.
- `partitions.csv` & `sdkconfig.defaults`: Defines 4 MB Flash dual-OTA partition map (`ota_0`/`ota_1` `0x1f0000` each, `otadata` `0x3f0000`), `240 MHz` CPU, `-O2` perf optimization, `USB_SERIAL_JTAG` console, and IRAM-safe `GPTimer`/`GPIO`/`LEDC` flags.
- `Mo-Dashboard.cmd` & [BLE OTA guide](docs/BLE-OTA.md): Windows launcher for `dashboard/server.py` and BLE OTA bootstrap/recovery guide.
- `main/connectivity/device_web.c` & `main/connectivity/device_ui.html`: ESP32-hosted control page available through saved LAN Wi-Fi or fallback AP. The board keeps up to four Wi-Fi profiles. This user page contains channel controls and Wi-Fi setup; build/flash remains on the laptop-only dashboard.

## Subdirectories & System Boundaries
- [main](./main/README.md) — Core ESP32-S3 firmware (`board_pins.h`, `signal_output.c`, `encoder.c`, `oled_test.c`, `ota_ble.c`, `main.c`).
- `tools/` — BLE OTA sender and unified system graph generator.
- `docs/` — Setup and recovery instructions.
- [web-ble](./web-ble/index.html) — Standalone Web Bluetooth page deployed to [https://ngxuy106.github.io/esp32-s3-dac-ble/](https://ngxuy106.github.io/esp32-s3-dac-ble/) via `.github/workflows/pages.yml`.
- `hardware/` — KiCad 10 PCB & schematic (`esp32_s3_Dac.kicad_pcb`, `.kicad_sch`), `JLCPCB_Production/` (Gerber/BOM/CPL), and `cad3d_enclosure/`.
- `build/`, `.ota-venv/` and `graphify-out/` — Build output, local Python environment and generated graphs.
- [dashboard](./dashboard/README.md) — Localhost HTTP/WinRT/Bleak bridge (`server.py`, `index.html`).

## Global Invariants
- `DEVICE_NAME` (`"ESP32-S3-DAC"`), BLE GATT service/command/OTA/channel UUIDs (`fa9f1000..1003-bd45-4fb0-a0e1-6485586046d1`), and `partitions.csv` MUST stay synchronized across `main/main.c`, `main/connectivity/ota_ble.c`, `tools/ble_ota.py`, and `dashboard/server.py`.
- Any pinout, schematic, PCB, or firmware module change MUST be followed by `python build_system_graph.py` to keep `graphify-out/system` and the Obsidian Vault synchronized.
- Hardware documentation ground truth resides in `C:\New folder\Obidian_emhuy\ESP32_S3_DAC\` and `C:\New folder\KicadProject_PCBDesign\esp32_s3_Dac\`.

## Global Side Effects
- Running `Build-FlashBLE.ps1` compiles into `build/` and (without `-BuildOnly`) overwrites the inactive OTA flash partition on the target board over BLE.
- Running `build_system_graph.py` overwrites `graphify-out/system/` and `C:\New folder\Obidian_emhuy\Graphify\ESP32S3_Connectivity_System\`.

## System Verification
- Firmware build & image integrity check: `.\Build-FlashBLE.ps1 -BuildOnly`
- Unified system graph check: `python build_system_graph.py --if-stale`
