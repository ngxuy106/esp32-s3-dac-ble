param([switch]$NoOpen)

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
$python = Join-Path $project '.ota-venv\Scripts\pythonw.exe'
$server = Join-Path $PSScriptRoot 'server.py'
$url = 'http://127.0.0.1:8765/'

if (!(Test-Path -LiteralPath $python)) {
    Write-Error 'Thiếu môi trường Python .ota-venv của dashboard.'
    exit 1
}

try {
    $current = Invoke-WebRequest -UseBasicParsing ($url + 'api/status') -TimeoutSec 2
    $currentState = $current.Content | ConvertFrom-Json
    $serverChanged = (Get-Item -LiteralPath $server).LastWriteTime -gt (Get-CimInstance Win32_Process -Filter ('ProcessId=' + (Get-NetTCPConnection -LocalAddress 127.0.0.1 -LocalPort 8765 -State Listen | Select-Object -First 1).OwningProcess)).CreationDate
    if (!$currentState.adminConfigured -or $serverChanged) {
        $listener = Get-NetTCPConnection -LocalAddress 127.0.0.1 -LocalPort 8765 -State Listen -ErrorAction Stop | Select-Object -First 1
        $serverProcess = Get-CimInstance Win32_Process -Filter ('ProcessId=' + $listener.OwningProcess)
        if (!$serverProcess -or $serverProcess.CommandLine -notlike ('*' + $server + '*')) {
            Write-Error 'Cổng 8765 đang do một ứng dụng khác sử dụng.'
            exit 1
        }
        if ($currentState.firmware.state -in @('starting', 'building', 'flashing')) { Write-Error 'Firmware đang chạy; hãy mở lại sau khi hoàn tất.'; exit 1 }
        Stop-Process -Id $listener.OwningProcess -ErrorAction Stop
        throw 'Khởi động lại dashboard cục bộ.'
    }
} catch {
    $previousLocalMode = $env:ESP32_DAC_LOCAL_FIRMWARE
    try {
        $env:ESP32_DAC_LOCAL_FIRMWARE = '1'
        Start-Process -FilePath $python -ArgumentList ('"' + $server + '"') -WorkingDirectory $project -WindowStyle Hidden
    } finally {
        $env:ESP32_DAC_LOCAL_FIRMWARE = $previousLocalMode
    }
    $ready = $false
    for ($attempt = 0; $attempt -lt 20; $attempt++) {
        Start-Sleep -Milliseconds 500
        try {
            $response = Invoke-WebRequest -UseBasicParsing ($url + 'api/status') -TimeoutSec 2
            if ($response.StatusCode -eq 200) {
                $ready = $true
                break
            }
        } catch {}
    }
    if (!$ready) {
        Write-Error 'Dashboard không khởi động được trên 127.0.0.1:8765.'
        exit 1
    }
}

Write-Output ('Dashboard ready at ' + $url)
if (!$NoOpen) {
    Start-Process -FilePath $url
}
