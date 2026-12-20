<#
.SYNOPSIS
  Serve the web UI from source with hot reload: save a .vue/.ts/.css file and the browser updates at once.

.DESCRIPTION
  The Vite dev server serves src_assets\common\assets\web and forwards /api and /covers to a running Vibepollo:

    powershell -ExecutionPolicy Bypass -File dev\ui.ps1                  # -> installed Vibepollo, http://127.0.0.1:5173/v2/
    powershell -ExecutionPolicy Bypass -File dev\ui.ps1 -Backend dev     # -> dev host (dev\host.ps1), http://127.0.0.1:5174/v2/

  Log in with that backend's Vibepollo username and password. Ctrl+C stops the server.
#>
param(
    [ValidateSet('installed', 'dev')][string]$Backend = 'installed',
    [int]$Port = 0
)
$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
$Web  = Join-Path $Root 'src_assets\common\assets\web'
$Npm  = 'C:\Program Files\nodejs\npm.cmd'
if (-not (Test-Path $Npm)) { $Npm = 'npm.cmd' }

$env:VIBEPOLLO_API_TARGET = if ($Backend -eq 'dev') { 'https://127.0.0.1:57990' } else { 'https://127.0.0.1:47990' }
if ($Port -eq 0) { $Port = if ($Backend -eq 'dev') { 5174 } else { 5173 } }

if (-not (Test-Path (Join-Path $Web 'node_modules'))) {
    Write-Host 'Installing web UI packages (first run only)...'
    & $Npm --prefix $Web ci
}

Write-Host "Web UI from source: http://127.0.0.1:$Port/v2/   (API -> $env:VIBEPOLLO_API_TARGET)" -ForegroundColor Green
Push-Location $Web
try { & $Npm run dev -- --port $Port --strictPort }
finally { Pop-Location }
