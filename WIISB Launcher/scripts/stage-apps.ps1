# Copies the other WIISB apps' NEWEST setup programs into src-tauri\apps so they are packed inside the launcher.
# Run by build.ps1 before the Tauri build. Missing installers are a hard error: a launcher without them can't install anything.
$ErrorActionPreference = "Stop"
$root = Join-Path $PSScriptRoot ".."
$workspace = Join-Path $root ".."
$dest = Join-Path $root "src-tauri\apps"
New-Item -ItemType Directory -Force $dest | Out-Null

$apps = @(
  @{ Name = "WIISB Chat";    Dir = "WIISB Chat\release";  Pattern = "WIISB Chat_*_x64-setup.exe";    To = "WIISB-Chat-setup.exe" },
  @{ Name = "WIISBROWSING";  Dir = "WIISBROWSING\release"; Pattern = "WIISBROWSING_*_x64-setup.exe"; To = "WIISBROWSING-setup.exe" },
  # WIISB Paint is portable: its package is a zip that the launcher unpacks per-user (run WIISB Paint\scripts\package.ps1 first).
  @{ Name = "WIISB Paint";   Dir = "WIISB Paint\dist";    Pattern = "WIISBPaint-portable.zip";       To = "WIISBPaint-portable.zip"; Fixed = $true },
  @{ Name = "WIISB Paint version"; Dir = "WIISB Paint\dist"; Pattern = "WIISBPaint-version.txt";    To = "WIISBPaint-version.txt"; Fixed = $true }
)
foreach ($a in $apps) {
  $dir = Join-Path $workspace $a.Dir
  # The newest version by number (0.1.10 is newer than 0.1.9), not by file date or name.
  if ($a.Fixed) {
    $newest = Get-ChildItem $dir -Filter $a.Pattern -ErrorAction SilentlyContinue | Select-Object -First 1
  } else {
    $newest = Get-ChildItem $dir -Filter $a.Pattern -ErrorAction SilentlyContinue |
      Where-Object { $_.Name -match '_(\d+\.\d+\.\d+)_x64' } |
      Sort-Object { [version]([regex]::Match($_.Name, '_(\d+\.\d+\.\d+)_x64').Groups[1].Value) } -Descending |
      Select-Object -First 1
  }
  if (-not $newest) { throw "$($a.Name) installer not found in $dir  (build that project's release first)" }
  Copy-Item $newest.FullName (Join-Path $dest $a.To) -Force
  "{0}: {1} -> {2:N1} MB" -f $a.To, $newest.Name, ((Get-Item (Join-Path $dest $a.To)).Length / 1MB)
}

# Electricity (the Roblox launcher) keeps its source outside this repository; set ELECTRICITY_DIR if it moves.
# It is built self-contained, so installing it never asks anyone to download .NET first. The setup is the program.
$electricity = if ($env:ELECTRICITY_DIR) { $env:ELECTRICITY_DIR } else { "D:\Roblox\Electricity" }
$project = Join-Path $electricity "src\Electricity\Electricity.csproj"
if (-not (Test-Path $project)) { throw "Electricity source not found in $electricity  (set ELECTRICITY_DIR)" }
$dotnet = Join-Path $env:LOCALAPPDATA "Microsoft\dotnet-sdk\dotnet.exe"
if (-not (Test-Path $dotnet)) { $dotnet = "dotnet" }
# Its own output folder, so the build in the project's dist folder is left as it is.
$out = Join-Path $root "src-tauri\target\electricity"
& $dotnet publish $project -c Release -o $out --self-contained true -p:EnableCompressionInSingleFile=true -p:DebugType=none --nologo -v quiet
if ($LASTEXITCODE -ne 0) { throw "Electricity build failed" }
Copy-Item (Join-Path $out "Electricity.exe") (Join-Path $dest "Electricity-setup.exe") -Force
"Electricity-setup.exe: {0:N1} MB" -f ((Get-Item (Join-Path $dest "Electricity-setup.exe")).Length / 1MB)
