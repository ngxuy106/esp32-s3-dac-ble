@echo off
cd /d "%~dp0"
echo.
echo   1. Web BLE - GitHub Pages
echo   2. Dashboard cuc bo - 127.0.0.1:8765
echo.
choice /c 12 /n /m "Chon 1 hoac 2: "
if errorlevel 255 exit /b 1
if errorlevel 2 goto local
if errorlevel 1 start "" "https://ngxuy106.github.io/esp32-s3-dac-ble/"
exit /b
:local
powershell -NoProfile -ExecutionPolicy Bypass -File "dashboard\start.ps1"
if errorlevel 1 pause
