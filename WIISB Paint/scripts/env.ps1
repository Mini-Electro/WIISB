# Shared environment discovery for build/test/package scripts. Dot-source this file.
$script:Root = Split-Path $PSScriptRoot -Parent
function Find-Qt {
    if ($env:WIISB_QT -and (Test-Path "$env:WIISB_QT\bin\Qt6Core.dll")) { return $env:WIISB_QT }
    $local = Get-ChildItem "$script:Root\.toolchain\Qt\*\msvc2022_64" -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1
    if ($local) { return $local.FullName }
    $global = Get-ChildItem "C:\Qt\*\msvc2022_64" -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1
    if ($global) { return $global.FullName }
    throw "Qt 6 (msvc2022_64) not found. Set WIISB_QT or run scripts\setup-toolchain.ps1"
}
function Enter-VsEnv {
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
    if (-not $vs) { $vs = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools" }
    $bat = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    if (-not (Test-Path $bat)) { throw "MSVC x64 tools not found at $bat" }
    $dump = cmd /c "`"$bat`" >nul 2>&1 && set"
    foreach ($line in $dump) { if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] } }
    $cmakeDir = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake'
    $env:PATH = "$cmakeDir\CMake\bin;$cmakeDir\Ninja;$env:PATH"
}
