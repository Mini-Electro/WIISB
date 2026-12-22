# Configure and build WIISB Paint (app + tests). Usage: .\scripts\build.ps1 [-Config Release|Debug] [-Clean]
param([ValidateSet('Release','Debug','RelWithDebInfo')][string]$Config = 'Release', [switch]$Clean)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\env.ps1"
Enter-VsEnv
$qt = Find-Qt
$bd = Join-Path $script:Root "build\$Config"
if ($Clean -and (Test-Path $bd)) { Remove-Item -Recurse -Force $bd }
# New .h files must be seen by Qt's moc step: touching CMakeLists forces a cheap re-scan.
(Get-Item (Join-Path $script:Root 'CMakeLists.txt')).LastWriteTime = Get-Date
cmake -S $script:Root -B $bd -G Ninja "-DCMAKE_BUILD_TYPE=$Config" "-DCMAKE_PREFIX_PATH=$qt"
if ($LASTEXITCODE) { throw "configure failed" }
cmake --build $bd
if ($LASTEXITCODE) { throw "build failed" }
# make the build runnable in place: deploy Qt next to the binaries
$bin = Join-Path $bd 'bin'
& "$qt\bin\windeployqt.exe" --no-translations --no-system-d3d-compiler --no-opengl-sw "$bin\WIISBPaint.exe" 2>&1 | Out-Null
& "$qt\bin\windeployqt.exe" --no-translations --no-system-d3d-compiler --no-opengl-sw "$bin\wiisb_tests.exe" 2>&1 | Out-Null
# the offscreen platform lets the tests run headless
Copy-Item "$qt\plugins\platforms\qoffscreen.dll" "$bin\platforms\" -Force
Write-Host "Built: $bin\WIISBPaint.exe"
