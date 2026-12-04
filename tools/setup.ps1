<#
.SYNOPSIS
    One-time setup for ESP32-S3 development (Windows).

.DESCRIPTION
    1. Fetches the pinned ESP-IDF submodule (sdk/esp-idf) and its own submodules.
    2. Installs the ESP32-S3 toolchains (xtensa-esp-elf GCC, RISC-V ULP GCC,
       OpenOCD, GDB, CMake, Ninja, ...) and the ESP-IDF Python environment into
       .espressif/ inside this repo, so nothing leaks into your user profile.

    Re-run it after changing the ESP-IDF version.

.EXAMPLE
    .\tools\setup.ps1
#>
$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$IdfPath  = Join-Path $RepoRoot 'sdk\esp-idf'
$env:IDF_TOOLS_PATH = Join-Path $RepoRoot '.espressif'

Push-Location $RepoRoot
try {
    Write-Host '==> Fetching ESP-IDF (sdk/esp-idf) and its submodules...' -ForegroundColor Cyan
    git submodule update --init --depth 1 sdk/esp-idf
    if ($LASTEXITCODE) { throw 'Fetching the ESP-IDF submodule failed.' }
    git -C $IdfPath submodule update --init --recursive --depth 1 --jobs 8
    if ($LASTEXITCODE) { throw 'Fetching the ESP-IDF submodules failed.' }

    Write-Host "==> Installing ESP32-S3 tools into $env:IDF_TOOLS_PATH ..." -ForegroundColor Cyan
    & (Join-Path $IdfPath 'install.ps1') esp32s3
    if ($LASTEXITCODE) { throw 'ESP-IDF install.ps1 failed.' }

    Write-Host ''
    Write-Host 'Setup complete. In each new PowerShell session run:' -ForegroundColor Green
    Write-Host '    . .\tools\env.ps1'
}
finally {
    Pop-Location
}
