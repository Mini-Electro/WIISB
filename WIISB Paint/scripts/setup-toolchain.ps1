# Installs Qt 6.8 LTS (MSVC 2022 x64) into .toolchain\Qt using aqtinstall. Needs Python 3 and internet access.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$tc = Join-Path $root '.toolchain'
New-Item -ItemType Directory -Force $tc | Out-Null
if (-not (Test-Path "$tc\venv")) { python -m venv "$tc\venv" }
& "$tc\venv\Scripts\python.exe" -m pip install --quiet aqtinstall
& "$tc\venv\Scripts\aqt.exe" install-qt windows desktop 6.8.3 win64_msvc2022_64 -O "$tc\Qt"
Write-Host "Qt installed under $tc\Qt"
