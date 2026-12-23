# Lets friends on other PCs join the chat server on this PC, through a free Cloudflare "quick tunnel".
# Sign-up needs the invite code in the link. Calls are switched off: their audio and video cannot use the tunnel.
# The address changes every time this is started, so friends need the new link each time.
param([string]$DataDir, [switch]$NoPrompt)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $DataDir) { $DataDir = Join-Path $root '.data' }
New-Item -ItemType Directory -Force $DataDir | Out-Null

if (Get-NetTCPConnection -LocalPort 4310 -State Listen -ErrorAction SilentlyContinue) {
  throw 'A WIISB Chat server is already running on this PC. Close its window first.'
}

$tools = Join-Path $root '.data\tools\cloudflared'
$tunnelExe = Join-Path $tools 'cloudflared.exe'
if (-not (Test-Path -LiteralPath $tunnelExe)) {
  if (-not $NoPrompt -and (Read-Host "Download Cloudflare's tunnel program (about 60 MB) from github.com/cloudflare? [Y/N]") -notmatch '^[Yy]') { exit 1 }
  New-Item -ItemType Directory -Force $tools | Out-Null
  $part = "$tunnelExe.part.exe"
  [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
  $ProgressPreference = 'SilentlyContinue'
  Invoke-WebRequest -UseBasicParsing 'https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-windows-amd64.exe' -OutFile $part
  $signature = Get-AuthenticodeSignature -LiteralPath $part
  if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch 'O="?Cloudflare') {
    Remove-Item -LiteralPath $part
    throw 'The download is not signed by Cloudflare, so it was not kept.'
  }
  Move-Item -LiteralPath $part $tunnelExe
}

$codeFile = Join-Path $DataDir 'join-code.txt'
if (-not (Test-Path -LiteralPath $codeFile)) {
  $bytes = New-Object byte[] 9
  [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($bytes)
  [IO.File]::WriteAllText($codeFile, (($bytes | ForEach-Object { $_.ToString('x2') }) -join ''))
}
$code = (Get-Content -LiteralPath $codeFile -Raw).Trim()

Push-Location $root
try {
  npm run build -w '@wiisb/server' | Out-Null
  if ($LASTEXITCODE) { throw 'The server did not build. Run npm install first.' }
  $log = Join-Path $DataDir 'tunnel.log'
  $tunnel = Start-Process $tunnelExe -ArgumentList 'tunnel', '--no-autoupdate', '--url', 'http://127.0.0.1:4310' `
    -NoNewWindow -PassThru -RedirectStandardError $log -RedirectStandardOutput "$log.out"
  try {
    $address = $null
    for ($i = 0; $i -lt 60 -and -not $address; $i++) {
      Start-Sleep 1
      if ($tunnel.HasExited) { throw "The tunnel stopped. See $log" }
      $address = [regex]::Match((Get-Content -LiteralPath $log -Raw -ErrorAction SilentlyContinue), 'https://[a-z0-9-]+\.trycloudflare\.com').Value
    }
    if (-not $address) { throw "No address from Cloudflare after a minute. See $log" }
    $link = "$address/#join=$code"
    if (-not $NoPrompt) { Set-Clipboard $link }
    Write-Host ''
    Write-Host 'Send this invite link to your friends (it is on your clipboard):' -ForegroundColor Cyan
    Write-Host "  $link" -ForegroundColor Green
    Write-Host ''
    Write-Host 'They paste it into "Invite link" on the WIISB Chat sign-in screen.'
    Write-Host 'You keep using http://127.0.0.1:4310 yourself. Close this window to stop.'
    Write-Host ''
    $env:HOST_FOR_FRIENDS = 'true'
    $env:JOIN_CODE = $code
    $env:HOST = '127.0.0.1'
    $env:PORT = '4310'
    $env:DATA_DIR = $DataDir
    node apps/server/dist/main.js
  } finally {
    if ($tunnel -and -not $tunnel.HasExited) { Stop-Process -Id $tunnel.Id -Force }
  }
} finally { Pop-Location }
