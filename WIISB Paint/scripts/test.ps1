# Runs the automated tests (synthetic input, known images). Usage: .\scripts\test.ps1 [-Config Release]
param([string]$Config = 'Release')
$bin = Join-Path (Split-Path $PSScriptRoot -Parent) "build\$Config\bin"
$env:QT_QPA_PLATFORM = 'offscreen'
& "$bin\wiisb_tests.exe" @args
exit $LASTEXITCODE
