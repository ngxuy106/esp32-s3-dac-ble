[CmdletBinding()]
param([string]$Address, [switch]$BuildOnly, [ValidatePattern('^COM[1-9][0-9]*$')][string]$UsbPort)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    . 'C:\Espressif\tools\Microsoft.v5.4.4.PowerShell_profile.ps1'
    if ($UsbPort) {
        if ($BuildOnly) { throw '-BuildOnly and -UsbPort cannot be combined.' }
        & "$env:IDF_PYTHON_ENV_PATH\Scripts\python.exe" "$env:IDF_PATH\tools\idf.py" -p $UsbPort flash
        if ($LASTEXITCODE -ne 0) { throw "USB flash failed on $UsbPort." }
        return
    }
    & "$env:IDF_PYTHON_ENV_PATH\Scripts\python.exe" "$env:IDF_PATH\tools\idf.py" build
    if ($LASTEXITCODE -ne 0) { throw 'ESP-IDF build failed.' }
    $sender = Join-Path $PSScriptRoot '.ota-venv\Scripts\python.exe'
    $otaTool = Join-Path $PSScriptRoot 'tools\ble_ota.py'
    & $sender $otaTool --check
    if ($LASTEXITCODE -ne 0) { throw 'Invalid firmware image.' }
    if (!$BuildOnly) {
        $options = @()
        if ($Address) { $options += @('--address', $Address) }
        & $sender $otaTool @options
        if ($LASTEXITCODE -ne 0) { throw 'BLE OTA did not verify.' }
    }
} finally {
    Pop-Location
}
