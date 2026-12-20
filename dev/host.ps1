<#
.SYNOPSIS
  Run our own build (build\sunshine.exe) beside the installed Vibepollo, without touching it.

.DESCRIPTION
  The dev host uses its own ports (base 57989, so the web UI is https://localhost:57990) and its own
  config folder (build\config: settings, login, paired clients, logs). The installed service keeps
  47989/47990 and C:\Program Files\Apollo\config.

    powershell -ExecutionPolicy Bypass -File dev\host.ps1 start     # start it hidden in the background
    powershell -ExecutionPolicy Bypass -File dev\host.ps1 status    # running? which ports?
    powershell -ExecutionPolicy Bypass -File dev\host.ps1 log       # follow its log
    powershell -ExecutionPolicy Bypass -File dev\host.ps1 stop      # stop only the dev host
    powershell -ExecutionPolicy Bypass -File dev\host.ps1 restart
    powershell -ExecutionPolicy Bypass -File dev\host.ps1 login     # set the dev host's own username/password (asks you)

  For the web UI only, there is no need to restart: dev\ui.ps1 -Backend dev serves the UI from source.
  Streaming from the dev host while the installed service also runs is untested (both use the same
  display and input drivers); stop ApolloService first if you want to stream from the dev build.
#>
param(
    [ValidateSet('start', 'stop', 'restart', 'status', 'log', 'login')][string]$Action = 'status',
    [int]$BasePort = 57989
)
$ErrorActionPreference = 'Stop'

$Root   = Split-Path -Parent $PSScriptRoot
$Exe    = Join-Path $Root 'build\sunshine.exe'
$Config = Join-Path $Root 'build\config'
$Logs   = Join-Path $Config 'logs'   # one sunshine-<date>-<time>.log per start
$WebUi  = "https://localhost:$($BasePort + 1)"

function Get-LatestLog {
    Get-ChildItem $Logs -Filter 'sunshine-*.log' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
}

function Get-DevHost {
    Get-Process sunshine -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $Exe }
}

function Show-Status {
    $p = Get-DevHost
    if ($p) {
        Write-Host "Dev host running (pid $($p.Id -join ', ')). Web UI: $WebUi   Config: $Config" -ForegroundColor Green
    } else {
        Write-Host 'Dev host not running.'
    }
    $svc = Get-Service ApolloService -ErrorAction SilentlyContinue
    if ($svc) { Write-Host "Installed Vibepollo (ApolloService): $($svc.Status), web UI https://localhost:47990" }
}

function Stop-DevHost {
    $p = Get-DevHost
    if (-not $p) { Write-Host 'Dev host not running.'; return }
    $p | Stop-Process -Force
    $p | ForEach-Object { $_.WaitForExit(10000) | Out-Null }
    Write-Host 'Dev host stopped.'
}

function Start-DevHost {
    if (-not (Test-Path $Exe)) { throw "No build at $Exe. Run dev\build.ps1 first." }
    if (Get-DevHost) { Show-Status; return }
    New-Item -ItemType Directory -Force $Config | Out-Null
    # key=value arguments override the config file for this run only.
    $hostArgs = @("port=$BasePort", 'sunshine_name=Vibepollo-Dev', 'system_tray=disabled')
    Start-Process -FilePath $Exe -ArgumentList $hostArgs -WorkingDirectory (Split-Path $Exe) -WindowStyle Hidden | Out-Null
    $deadline = (Get-Date).AddSeconds(30)
    while ((Get-Date) -lt $deadline) {
        if (Get-NetTCPConnection -State Listen -LocalPort ($BasePort + 1) -ErrorAction SilentlyContinue) { break }
        if (-not (Get-DevHost)) { break }
        Start-Sleep -Milliseconds 500
    }
    if (-not (Get-DevHost)) {
        $l = Get-LatestLog
        Write-Host "Dev host exited during startup. Last log lines ($($l.FullName)):" -ForegroundColor Red
        if ($l) { Get-Content $l.FullName -Tail 20 }
        exit 1
    }
    Show-Status
}

function Set-DevLogin {
    # The dev host has its own login, separate from the installed Vibepollo. Typed here, never echoed or stored in plain text.
    $user = Read-Host 'Dev host username'
    $secure = Read-Host 'Dev host password' -AsSecureString
    $pass = [Runtime.InteropServices.Marshal]::PtrToStringBSTR([Runtime.InteropServices.Marshal]::SecureStringToBSTR($secure))
    if (-not $user -or -not $pass) { Write-Host 'Username and password are required; nothing changed.' -ForegroundColor Yellow; return }
    $wasRunning = [bool](Get-DevHost)
    Stop-DevHost
    $p = Start-Process -FilePath $Exe -ArgumentList '--creds', $user, $pass -WorkingDirectory (Split-Path $Exe) -WindowStyle Hidden -PassThru -Wait
    $pass = $null
    if ($p.ExitCode -ne 0) { Write-Host "Setting the login failed (exit $($p.ExitCode))." -ForegroundColor Red; return }
    Remove-Item (Join-Path $Config 'dev-login.txt') -ErrorAction SilentlyContinue   # the generated test login no longer applies
    Write-Host "Dev host login set for user '$user'." -ForegroundColor Green
    if ($wasRunning) { Start-DevHost }
}

switch ($Action) {
    'start'   { Start-DevHost }
    'stop'    { Stop-DevHost }
    'restart' { Stop-DevHost; Start-DevHost }
    'status'  { Show-Status }
    'login'   { Set-DevLogin }
    'log'     { $l = Get-LatestLog; if ($l) { Get-Content $l.FullName -Tail 40 -Wait } else { Write-Host "No log yet in $Logs" } }
}
