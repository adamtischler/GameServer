# Build HostAgent + hostctl into .\dist (Release, framework-dependent: needs the .NET 10 runtime, already installed).
# Run from anywhere:  powershell -ExecutionPolicy Bypass -File scripts\build.ps1
# If the agent is running from dist, this stops it first (files would be locked) and restarts it afterwards.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root 'dist'

$wasRunning = $false
$running = Get-Process HostAgent -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$dist\*" }
if ($running) {
    $wasRunning = $true
    try { Invoke-RestMethod -Method Post -Uri 'http://127.0.0.1:47800/api/shutdown' -TimeoutSec 3 | Out-Null } catch {}
    $running | Wait-Process -Timeout 10 -ErrorAction SilentlyContinue
    Get-Process HostAgent -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$dist\*" } | Stop-Process -Force
}

dotnet publish (Join-Path $root 'src\HostAgent\HostAgent.csproj') -c Release -o $dist --nologo -v quiet
if ($LASTEXITCODE) { throw 'HostAgent publish failed' }
dotnet publish (Join-Path $root 'src\hostctl\hostctl.csproj') -c Release -o $dist --nologo -v quiet
if ($LASTEXITCODE) { throw 'hostctl publish failed' }
Write-Host "Built into $dist"

if ($wasRunning) {
    $task = Get-ScheduledTask -TaskName HostAgent -ErrorAction SilentlyContinue
    if ($task) { Start-ScheduledTask -TaskName HostAgent } else { Start-Process (Join-Path $dist 'HostAgent.exe') -WorkingDirectory $dist }
    Write-Host 'Restarted the agent.'
}
