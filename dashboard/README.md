# dashboard (Local PC Control Web UI & Bridge)

## Overview
Localhost web interface (`http://127.0.0.1:8765/`) and Python HTTP/WinRT/Bleak bridge used to pair, connect, ping, and trigger ESP-IDF build + BLE OTA updates for `ESP32-S3-DAC`, alongside a simulated 4-channel waveform preview.

## Interface
- `server.py`:
  - `ThreadingHTTPServer(("127.0.0.1", 8765), Handler)`: Serves `index.html` (`GET /`) and JSON endpoints under strict `Host: 127.0.0.1:8765` and `Origin: http://127.0.0.1:8765` checks:
    - `GET /api/status` — returns BLE/Wi-Fi state, build job progress, last 50 event logs, and a board model parsed from `main/board_pins.h` and `main/waveform/signal_output.c`.
    - `GET /api/device-status?ip=<private IPv4>` — reads the board's `/api/status` with a short timeout for live Wi-Fi/BLE, channel, uptime, OTA partition, and last reset reason. Only private network addresses are accepted.
    - `POST /api/device-wifi` only saves a selected 2.4 GHz network on the board. `POST /api/device-wifi-action` sends an explicit connect or disconnect command. Both check that a private IPv4 address answers as `ESP32-S3-DAC`; passwords are never written to the local event log. The dashboard can first connect Windows to the board's fallback AP after the user's confirmation.
    - `POST /api/ble-on`, `POST /api/ble-off`, `POST /api/ping` — manages Bleak GATT client and writes/verifies `PING` -> `PONG` on `COMMAND` UUID `fa9f1001-bd45-4fb0-a0e1-6485586046d1`.
    - `GET /api/ble-channels`, `POST /api/ble-save-channel` — authenticated BLE read of all four channel settings and write of one channel through characteristic `fa9f1003-...`; the write is read back and compared before reporting success.
    - `POST /api/wifi-on`, `POST /api/wifi-off` — connects/disconnects Windows WLAN adapter to `ESP32-S3-DAC` via WinRT `WiFiAdapter`.
    - `GET /api/usb-ports` lists COM ports from ESP-IDF's pySerial environment.
    - `POST /api/build`, `POST /api/flash`, `POST /api/usb` authenticate the request and start one firmware task at a time.
- `index.html`: Single-page UI with a source-derived board/pin view by default, optional simulated waveform canvas (`plot()`), BLE control for CH1–CH4, a 2.4 GHz network form for the board, a verified link opening the board page in a new tab, firmware build/OTA progress, and credential prompt. The source-derived view does not prove that firmware is installed on a device; voltage figures are theoretical.

## Invariants
- HTTP server MUST bind strictly to `127.0.0.1:8765` and reject requests whose `Host` or `Origin` headers do not match `127.0.0.1:8765`.
- The board provisioning proxy MUST accept only a private IPv4 target that responds with the expected board status, follow no redirects or system proxy, and avoid logging Wi-Fi passwords.
- The loopback server checks Host and Origin for firmware requests. It requires the configured administrator password or a generated token for the local session started by `start.ps1`. The launcher leaves an active firmware task running.
- `start_firmware("flash")` MUST disconnect any active dashboard `BleakClient` session (`action("ble-off")`) before invoking `tools/ble_ota.py` so Windows BLE handles do not collide.
- `COMMAND` UUID (`fa9f1001-bd45-4fb0-a0e1-6485586046d1`) and device `NAME` (`ESP32-S3-DAC` imported from `../tools/ble_ota.py`) MUST stay synchronized with `main/main.c`.

## Side Effects
- Spawns subprocesses (`powershell.exe -File Build-FlashBLE.ps1 -BuildOnly` and `.ota-venv/Scripts/python.exe tools/ble_ota.py`).
- Mutates Windows Bluetooth pairing / BLE GATT connection and Windows Wi-Fi adapter connection state via `winrt`.

## Verification
- Run: `.\.ota-venv\Scripts\python.exe -m py_compile dashboard\server.py`
- Launch UI via `Mo-Dashboard.cmd` and check `GET http://127.0.0.1:8765/api/status` returns HTTP 200 JSON.
## Mở dashboard và nạp qua USB

Chạy `Mo-Dashboard.cmd` từ thư mục dự án. Chọn **1** để mở [Web BLE](https://ngxuy106.github.io/esp32-s3-dac-ble/) hoặc **2** để mở dashboard cục bộ. Trình mở không yêu cầu nhập mật khẩu. Dashboard dùng mã phiên cho thao tác firmware trong chế độ cục bộ. Nếu đã cấu hình `ESP32_DAC_ADMIN_PASSWORD` trước khi khởi động, thao tác firmware tiếp tục yêu cầu mật khẩu đó.

Cắm cáp USB dữ liệu, bấm **Quét cổng USB**, chọn cổng COM của ESP32-S3, rồi bấm **Build & nạp USB**. Dashboard chỉ chạy bước ghi flash khi build thành công và cổng vẫn xuất hiện. Khi build, phần trăm tính theo tác vụ Ninja. Khi ghi USB, phần trăm tính theo vùng flash đang ghi.

