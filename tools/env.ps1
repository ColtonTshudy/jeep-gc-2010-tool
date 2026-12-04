# Activates the repo-local ESP-IDF environment (idf.py, toolchains) in the
# current PowerShell session. Must be *dot-sourced*, not executed:
#
#   . .\tools\env.ps1
$env:IDF_TOOLS_PATH = Join-Path (Split-Path -Parent $PSScriptRoot) '.espressif'
. (Join-Path (Split-Path -Parent $PSScriptRoot) 'sdk\esp-idf\export.ps1')
