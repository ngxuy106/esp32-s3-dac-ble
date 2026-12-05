# Lưu trữ BOM Biến thể "Mạch VN" (Không dùng cho `esp32_s3_Dac` JLCPCB)

Thư mục này chứa 2 tệp BOM lưu trữ của biến thể mạch khác ("Mạch VN" — dùng `MCP4922-E/SL SOIC-14`, `USBLC6-2SC6`, linh kiện `0805`, `BarrelJack`), được tách ra khỏi thư mục gốc `JLCPCB_Production/` để tránh nhầm lẫn khi đặt linh kiện cho thiết kế **`esp32_s3_Dac` v1.0** đặt gia công Trung Quốc (JLCPCB):

- `bom_lk_bản_đặtVN.csv`
- `bom_gop_2_mach_ThegioiIC.csv`

Đối với bo `esp32_s3_Dac` v1.0 hiện hành, luôn sử dụng:
- `../esp32_s3_Dac_BOM.csv` (35 dòng / 69 linh kiện chuẩn)
- `../esp32_s3_Dac_BOM_ThegioiIC.csv` (29 dòng đặt hàng)
- `../esp32_s3_Dac_JLCPCB_Gerber.zip`
