@echo off
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$ErrorActionPreference = 'Stop';" ^
  "Write-Host '=== QUET CONG COM & NAP FIRMWARE ESP32-S3 ===' -ForegroundColor Cyan;" ^
  "$ports = Get-CimInstance Win32_PnPEntity -Filter \"PNPClass='Ports'\" | Where-Object { $_.Name -match '\((COM\d+)\)' } | ForEach-Object { [pscustomobject]@{ Com = $Matches[1]; Name = $_.Name; IsEsp = ($_.DeviceID -match 'VID_303A') } } | Sort-Object @{Expression='IsEsp';Descending=$true}, Com;" ^
  "if ($ports) { Write-Host 'Cong COM dang cam:'; $i = 1; foreach ($p in $ports) { $tag = if ($p.IsEsp) { ' [ESP32-S3]' } else { '' }; Write-Host ('  ' + $i + '. ' + $p.Com + ' - ' + $p.Name + $tag); $i++ } } else { Write-Host 'Chua thay cong COM nao dang cam.' -ForegroundColor Yellow };" ^
  "Write-Host '';" ^
  "Write-Host '  [1] Build & Nap qua USB (tu chon cong COM)';" ^
  "Write-Host '  [2] Build & Nap khong day qua BLE';" ^
  "Write-Host '  [3] Chi Build kiem tra (khong nap)';" ^
  "$mode = Read-Host 'Chon (1/2/3, Enter = 1)'; if (-not $mode) { $mode = '1' };" ^
  "if ($mode -eq '1') {" ^
  "  if (-not $ports) { throw 'Khong tim thay cong COM. Hay cam cap USB vao cong USB-C tren mach.' };" ^
  "  $espPorts = @($ports | Where-Object { $_.IsEsp });" ^
  "  if ($espPorts.Count -eq 1) { $target = $espPorts[0].Com; Write-Host ('Tu dong chon: ' + $target) -ForegroundColor Green }" ^
  "  elseif ($ports.Count -eq 1) { $target = $ports[0].Com; Write-Host ('Tu dong chon: ' + $target) -ForegroundColor Green }" ^
  "  else { $idx = Read-Host ('Chon so thu tu cong COM (1-' + $ports.Count + ')'); $target = $ports[[int]$idx - 1].Com };" ^
  "  & '.\Build-FlashBLE.ps1' -UsbPort $target;" ^
  "} elseif ($mode -eq '2') {" ^
  "  & '.\Build-FlashBLE.ps1';" ^
  "} elseif ($mode -eq '3') {" ^
  "  & '.\Build-FlashBLE.ps1' -BuildOnly;" ^
  "} else { throw 'Lua chon khong hop le.' }"
echo.
pause
