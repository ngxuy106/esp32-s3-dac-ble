# Nạp firmware ESP32-S3 qua BLE trên Windows

Chạy PowerShell tại thư mục gốc `ESP32S3_Connectivity`. Máy hiện tại đã có ESP-IDF 5.4.4 và môi trường Python riêng cho Bleak.

## Khi sửa code

Cấp nguồn cho board và ngắt kết nối ứng dụng BLE khác. Chạy:

```powershell
.\Build-FlashBLE.ps1
```

Script build lại project, kiểm tra file ứng dụng, gửi qua BLE, đợi board khởi động lại rồi đối chiếu SHA-256 của firmware đang chạy. Dòng cuối khi thành công là `Verified running firmware over BLE.` Có thể dùng `-BuildOnly` để chỉ build và kiểm tra file. Nếu có nhiều board cùng tên, tìm địa chỉ rồi chọn board:

```powershell
.\.ota-venv\Scripts\python tools\ble_ota.py --scan
.\Build-FlashBLE.ps1 -Address 'XX:XX:XX:XX:XX:XX'
```

## Nạp lần đầu hoặc khôi phục qua USB

Cắm cáp USB dữ liệu, xác định đúng cổng COM rồi chạy (ví dụ COM22):

```powershell
. C:\Espressif\tools\Microsoft.v5.4.4.PowerShell_profile.ps1
idf.py -p COM22 -b 115200 flash
```

Lệnh USB ghi bootloader, bảng phân vùng, dữ liệu chọn slot và ứng dụng. Các lần nâng cấp BLE chỉ thay ứng dụng ở slot còn lại. Giữ bộ nhận OTA, UUID và bảng phân vùng tương thích trong các bản mới nếu muốn tiếp tục cập nhật qua BLE. Nếu mất kết nối giữa lúc truyền, chạy lại từ đầu.

Công cụ dùng passkey phát triển từ main/main.c cho lần ghép đôi đầu tiên. Khi thiết lập lại thư mục Python cho công cụ:

```powershell
py -3.12 -m venv .ota-venv
.\.ota-venv\Scripts\python -m pip install bleak==3.1.0
```
