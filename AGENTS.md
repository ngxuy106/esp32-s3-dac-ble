# ESP32S3_Connectivity — Project Agent Rules (Unified Hardware + Firmware)

## 1. Đồ thị hợp nhất Phần cứng + Firmware (Bắt buộc đọc trước)
Dự án này hợp nhất **cả phần cứng (KiCad PCB `esp32_s3_Dac.kicad_pcb`, 6 file `Obidian_emhuy\ESP32_S3_DAC\*.md`) lẫn toàn bộ mã Firmware/Dashboard** vào **một bản đồ tri thức duy nhất**:
- **System Graph cục bộ:** `graphify-out\system\graphify-out\graph.json` (`360+ nodes`, `69 PCB nets`, hàm C/Python, callback, HTML API, file cấu hình).
- **Obsidian hợp nhất:** `C:\New folder\Obidian_emhuy\Graphify\ESP32S3_Connectivity_System\` (cùng Vault với `ESP32_S3_DAC\00_INDEX_ESP32_S3_DAC.md`).

### Quy trình bắt buộc khi AI vào phiên làm việc
1. **Kiểm tra độ mới (Freshness Check) trước khi đọc graph:**
   ```powershell
   python build_system_graph.py --if-stale
   ```
   - Nếu trả về `FRESH`: dùng ngay graph hiện tại.
   - Nếu có thay đổi file nguồn (Firmware, Dashboard, KiCad PCB/Schematic, tài liệu `ESP32_S3_DAC\*.md`) hoặc đồ thị **cũ quá 7 ngày** (`STALE`), lệnh `--if-stale` sẽ tự động rebuild lại toàn bộ đồ thị hợp nhất + đồng bộ Obsidian.
2. **Truy vấn Graph-First trước khi `read_file`/grep toàn bộ repo:**
   ```powershell
   $GR = "C:\Users\PC\.gemini\config\skills\graphify\scripts\graphify_run.py"
   python $GR overview "graphify-out\system"
   python $GR query "graphify-out\system" "<câu hỏi phần cứng hoặc firmware>" --depth 2 --budget 2000
   python $GR explain "graphify-out\system" "<TenHam_Hoac_LinhKien_SW4_U4_J5>"
   python $GR affected "graphify-out\system" "<NodeSeSua>" --depth 2
   ```
3. **Bắt buộc cập nhật lại (`python build_system_graph.py`) sau khi:**
   - Thêm/xóa/đổi tên file nguồn hoặc module mới (DAC `MCP4822`, PWM, Keypad, OLED...).
   - Sửa pinout, linh kiện PCB, sơ đồ nguyên lý hoặc cập nhật tài liệu trong `ESP32_S3_DAC\`.
   - Refactor nhiều hàm, đổi API web `/api/*`, đổi `partitions.csv` hoặc `sdkconfig`.
   - Đồ thị đã lâu chưa cập nhật (> 7 ngày).

### Lưu ý kiểm chứng bổ sung
- Khi sửa `CMakeLists.txt`, `partitions.csv`, `sdkconfig`, hoặc đổi giao thức BLE/HTTP, luôn đối chiếu trực tiếp file gốc bằng `read_file` sau khi khoanh vùng từ graph.

## 2. Nguồn chân lý phần cứng & Tra cứu Datasheet
- **Tài liệu phần cứng gốc (Obsidian):** `C:\New folder\Obidian_emhuy\ESP32_S3_DAC\00_INDEX_ESP32_S3_DAC.md` và `01_Pinout_va_GPIO.md` — không suy đoán chân mặc định của DevKitC (`GPIO19/20` là Native USB-C; `GPIO35/36/37` để trống cho Octal PSRAM).
- **Thông số phần cứng cốt lõi đã xác minh (bo `esp32_s3_Dac` v1.0):**
  - **MCU:** `ESP32-S3-WROOM-1` (`U1`, 4 MB Flash trong `sdkconfig`, 3.3 V, 4 strapping pins `GPIO0/3/45/46`, pull-up nội `R_PU ≈ 45 kΩ`).
  - **CH1/CH2 Analog DAC:** `MCP4822` (`U4`, Dual 12-bit SPI DAC, $V_{\text{ref}} = 2.048\text{ V}$, Gain `1x`/`2x`, SPI tối đa `20 MHz`, `CS=IO10`, `SDI=IO11`, `SCK=IO12`, `LDAC=IO13`, nguồn `3V3_A`) → Lọc tích cực Sallen-Key bậc 2 `MCP6002` (`U5`, GBWP `1 MHz`, Rail-to-Rail I/O, $f_c = 15.65\text{ kHz}$, $Q = 0.833$) → trở cách ly `100 Ω` → `J4.4/J4.5` (DC) & `J6` Audio 3.5 mm (AC, $f_{c,\text{HPF}} = 0.159\text{ Hz}$).
  - **CH3/CH4 PWM Filtered:** `IO21` (`PWM_CH3`) & `IO14` (`PWM_CH4`) → Lọc RC thụ động 2 tầng ($f_c = 15.39\text{ kHz}$) → `J4.2/J4.3`.
  - **UI & Ngoại vi:** OLED I2C `SSD1306` `0.96" (128×64)` (`J2`: `3V3-GND-SCL(IO9)-SDA(IO8)`; hiện đang test trên `J5`: `IO7/IO16` qua `BOARD_OLED_PORT_J5 = 1` trong `main/board_pins.h`, không có trở pull-up I2C trên PCB chính), EC11 Encoder (`SW4`: `IO4/IO5/IO6`, có lọc RC `10k + 4.7nF`), Keypad 4x4 (`J7`: `IO2, IO42..38, IO48, IO47` — chưa dùng), LED trạng thái (`D3`: `IO1` Active HIGH).
  - **Nguồn:** USB-C 5V (`J1`) hoặc `VIN` 7.5–12V (`J3` → `L7805`) qua 2 diode `SS14` → `AMS1117-3.3` (`/3V3`) → lọc RC `10R + 10uF` (`/3V3_A`).
- **NotebookLM (`nlm`):** Sổ tay `esp32-s3-dac` (`c4e845a3-8512-4ade-ae2e-90be82934903`, **14 nguồn `ready`**; riêng `MCP6002 DS20001733K.pdf` cần tải PDF thủ công qua trình duyệt để nạp `--file` do Microchip chặn crawler):
  - 6 file thiết kế mạch `ESP32_S3_DAC\*.md`
  - 3 PDF chính hãng Espressif: `ESP32-S3-WROOM-1 Datasheet`, `ESP32-S3 Hardware Design Guidelines`, `ESP32-S3 Technical Reference Manual`
  - Datasheet IC ngoại vi: `MCP4822` (`20002249B.pdf`), `SSD1306` (`SSD1306.pdf`), `MCP6002` (`DS20001733K`)
  - Tài liệu API **ESP-IDF v5.4 (ESP32-S3)**: `SPI Master`, `I2C`, `LEDC (PWM)`
  ```powershell
  nlm notebook query esp32-s3-dac "<câu hỏi>"
  ```
- **Espressif Docs MCP (`espressif-docs`):** Tra cứu API ESP-IDF 5.4.4 chính hãng (`https://mcp.espressif.com/docs`).

## 3. Build, Flash & BLE OTA
- Build kiểm tra: `.\Build-FlashBLE.ps1 -BuildOnly`
- Build & nạp không dây: `.\Build-FlashBLE.ps1`
- Giữ nguyên bộ nhận OTA (`main/connectivity/ota_ble.c`), UUID dịch vụ OTA và `partitions.csv` để không mất khả năng cập nhật qua BLE.
