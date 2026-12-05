# Rà soát firmware ESP32-S3 DAC

| Hạng mục | Kết quả đối chiếu |
| --- | --- |
| Board và cấu hình | [OBSERVED] ESP32-S3, flash 4 MiB. GPIO của LED, EC11, SPI DAC, PWM và cổng thử OLED khớp với tài liệu pinout của bo. |
| BLE | [TESTED] Bốn UUID dịch vụ, lệnh, kênh và OTA khớp với các client tương ứng. [OBSERVED] PING/PONG và gói kênh 12 byte đọc, 5 byte ghi được giữ nguyên. |
| OTA | [TESTED] Hai slot ứng dụng có kích thước bằng nhau, không chồng lấn và nằm trong 4 MiB. [OBSERVED] Firmware kiểm tra SHA-256 trước khi chọn slot khởi động. Cấu hình hiện tại chưa bật tự rollback nếu ứng dụng mới không khởi động thành công. |
| Ngõ ra | [OBSERVED] CH1/CH2 qua MCP4822. CH3/CH4 qua PWM điều chế theo mẫu sin rồi qua lọc RC. [DERIVED] Tần số cập nhật 62,5 kHz tương ứng ngân sách 16 µs mỗi lần ngắt. [UNKNOWN] Thời gian ISR cực đại, jitter và biên độ thực khi chạy đồng thời BLE/Wi-Fi. |
| OLED | [OBSERVED] Bản mã hiện tại chạy SSD1306 128×64, thử trên J5 với IO7/IO16. Người dùng xác nhận bo hiện dùng màn 0,96 inch (128×64) trên J5. J2 là cổng theo thiết kế PCB, chưa chuyển sang sử dụng. |
| EC11 và dữ liệu kênh | [OBSERVED] Giới hạn 1–9999 Hz và 0–100% áp dụng cho cả BLE và HTTP. Các thông số được lưu qua NVS. |
| Wi-Fi | [OBSERVED] Worker bắt đầu kết nối STA theo lệnh người dùng. Khi hết 12 giây mà chưa có IP, worker báo lỗi nhưng chưa hủy lần kết nối đang diễn ra. [HYPOTHESIS] DHCP phản hồi muộn có thể làm trạng thái chuyển từ lỗi sang đã kết nối. |

`Build-FlashBLE.ps1 -BuildOnly` kiểm tra cả build và image. Dashboard localhost đã được kiểm tra với `GET /` và `GET /api/status`. Bản rà soát này chưa chạy thử BLE OTA hoặc đo ngõ ra trên mạch thật.
