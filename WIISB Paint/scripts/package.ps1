# Builds Release, then assembles a portable folder (dist\WIISBPaint-portable) and a zip.
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File scripts\package.ps1
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
& "$PSScriptRoot\build.ps1" -Config Release
$qt = Find-Qt
$root = $script:Root
$bin = Join-Path $root 'build\Release\bin'
$out = Join-Path $root 'dist\WIISBPaint-portable'
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force $out | Out-Null
Copy-Item "$bin\WIISBPaint.exe" $out
# deploy only what the app needs (no test runner, no offscreen plugin)
& "$qt\bin\windeployqt.exe" --release --no-translations --no-system-d3d-compiler --no-opengl-sw --no-compiler-runtime "$out\WIISBPaint.exe" | Out-Null
# Visual C++ runtime: copy the app-local copies so the folder runs on a clean machine
$crt = Get-ChildItem "$env:VCToolsRedistDir\x64\Microsoft.VC*.CRT\*.dll" -ErrorAction SilentlyContinue
if (-not $crt) { $crt = Get-ChildItem "${env:ProgramFiles}\Microsoft Visual Studio\*\*\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT\*.dll" -ErrorAction SilentlyContinue | Select-Object -First 8 }
foreach ($d in $crt) { Copy-Item $d.FullName $out -Force }
foreach ($f in 'README.md','docs\FORMAT.md','docs\M10K_CHECKLIST.md') {
  $p = Join-Path $root $f
  if (Test-Path $p) { Copy-Item $p $out }
}
# The version travels in the package and beside it: WIISB Launcher compares the two to offer an update.
$version = [regex]::Match((Get-Content (Join-Path $root 'src\ui\AppInfo.h') -Raw), 'WP_APP_VERSION "([^"]+)"').Groups[1].Value
if (-not $version) { throw 'No version found in AppInfo.h' }
[IO.File]::WriteAllText((Join-Path $out 'version.txt'), $version)
[IO.File]::WriteAllText((Join-Path $root 'dist\WIISBPaint-version.txt'), $version)
$zip = Join-Path $root 'dist\WIISBPaint-portable.zip'
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path "$out\*" -DestinationPath $zip
$mb = [math]::Round((Get-ChildItem $out -Recurse | Measure-Object Length -Sum).Sum / 1MB, 1)
Write-Host "Portable folder: $out  ($mb MB)"
Write-Host "Zip: $zip"
Write-Host "Run: $out\WIISBPaint.exe"
