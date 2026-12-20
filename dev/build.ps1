<#
.SYNOPSIS
  Rebuild our Vibepollo into build\ (stopping and restarting the dev host around it).

.DESCRIPTION
    powershell -ExecutionPolicy Bypass -File dev\build.ps1            # full build: C++ host + web UI (incremental)
    powershell -ExecutionPolicy Bypass -File dev\build.ps1 -WebOnly   # only the web UI into build\assets\web\v2 (~seconds)

  Needs MSYS2 UCRT64 at C:\msys64 (GCC, CMake, Ninja) and Node at C:\Program Files\nodejs.
  The first configure was done once with the options in dev\README.md; this script only rebuilds.
  -WebOnly is enough when only the UI changed and you want the dev host itself (port 57990) to serve it;
  while iterating, dev\ui.ps1 is faster (no build at all).
#>
param([switch]$WebOnly)
$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
$Host_ = Join-Path $PSScriptRoot 'host.ps1'
$Npm  = 'C:\Program Files\nodejs\npm.cmd'

if ($WebOnly) {
    & $Npm --prefix (Join-Path $Root 'src_assets\common\assets\web') run build
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host 'Web UI built into build\assets\web\v2. Reload the dev host page (no restart needed).' -ForegroundColor Green
    exit 0
}

$wasRunning = [bool](Get-Process sunshine -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq (Join-Path $Root 'build\sunshine.exe') })
if ($wasRunning) { & powershell -NoProfile -ExecutionPolicy Bypass -File $Host_ stop }   # the running exe is locked

$unixRoot = '/' + $Root.Substring(0, 1).ToLower() + ($Root.Substring(2) -replace '\\', '/')
$env:MSYSTEM = 'UCRT64'
$env:CHERE_INVOKING = '1'
$started = Get-Date
& C:\msys64\usr\bin\bash.exe -lc "export PATH='/c/Program Files/nodejs':`"`$PATH`"; cd '$unixRoot' && cmake --build build --target all"
$code = $LASTEXITCODE
Write-Host ("Build {0} in {1:n0} s." -f $(if ($code -eq 0) { 'succeeded' } else { 'FAILED' }), ((Get-Date) - $started).TotalSeconds) `
    -ForegroundColor $(if ($code -eq 0) { 'Green' } else { 'Red' })

if ($wasRunning -and $code -eq 0) { & powershell -NoProfile -ExecutionPolicy Bypass -File $Host_ start }
exit $code
