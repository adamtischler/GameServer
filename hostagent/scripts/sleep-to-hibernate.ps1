<#
.SYNOPSIS
  Make "sleep" end in hibernate, the one low-power state Moonlight can wake this PC from.

.DESCRIPTION
  Moonlight's Wake-on-LAN works from hibernate (verified), but not from Modern Standby sleep: this desktop never
  reaches the deep idle state (DRIPS) in which Windows arms the network card for magic packets.
  This script changes three things in the active power plan (plugged in / AC only, plus the Start menu):
    1. Hibernate after 60 s in sleep (was 48 h). On Modern Standby PCs this timer counts from the moment the PC
       falls asleep, so Start > Sleep and the idle sleep timer both end in hibernate a minute later.
    2. Power button = Hibernate (was Sleep).
    3. Show "Hibernate" in the Start menu power options.
  The idle "sleep after" timer is left as it is.

    powershell -ExecutionPolicy Bypass -File sleep-to-hibernate.ps1            # status only (no admin needed)
    powershell -ExecutionPolicy Bypass -File sleep-to-hibernate.ps1 -Apply     # admin terminal
    powershell -ExecutionPolicy Bypass -File sleep-to-hibernate.ps1 -Revert    # admin terminal, restores the backup

  The original values are saved to hostagent\data\sleep-to-hibernate-backup.json before anything changes.
#>
param([switch]$Apply, [switch]$Revert, [int]$HibernateAfterSeconds = 60)
$ErrorActionPreference = 'Stop'

$SubSleep   = '238c9fa8-0aad-41ed-83f4-97be242c8f20'   # SUB_SLEEP
$Hibernate  = '9d7815a6-7ee4-497e-8888-515a05f02364'   # HIBERNATEIDLE (seconds)
$Standby    = '29f6c1db-86da-48c5-9fdb-f2b67b1f44da'   # STANDBYIDLE (seconds), read only
$SubButtons = '4f971e89-eebd-4455-a8de-9e59040e7347'   # SUB_BUTTONS
$PowerBtn   = '7648efa3-dd9c-4e3e-b566-50f929386280'   # PBUTTONACTION: 0 nothing, 1 sleep, 2 hibernate, 3 shut down, 4 display off
$FlyoutKey  = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\FlyoutMenuSettings'
$DataDir    = Join-Path (Split-Path -Parent $PSScriptRoot) 'data'
$Backup     = Join-Path $DataDir 'sleep-to-hibernate-backup.json'

function Test-Admin {
    ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Get-AcValue($sub, $setting) {
    # /qh also shows hidden settings such as the power button action.
    $line = powercfg /qh SCHEME_CURRENT $sub $setting | Select-String 'Current AC Power Setting Index: (0x[0-9a-fA-F]+)'
    if ($line) { [Convert]::ToInt32($line.Matches[0].Groups[1].Value, 16) } else { $null }
}

function Get-State {
    $f = Get-ItemProperty $FlyoutKey -ErrorAction SilentlyContinue
    [pscustomobject]@{
        HibernateAfter     = Get-AcValue $SubSleep $Hibernate
        PowerButton        = Get-AcValue $SubButtons $PowerBtn
        ShowHibernate      = if ($f -and $null -ne $f.ShowHibernateOption) { [int]$f.ShowHibernateOption } else { $null }
    }
}

function Show-Status {
    $s = Get-State
    $standby = Get-AcValue $SubSleep $Standby
    $btn = switch ($s.PowerButton) { 0 { 'Do nothing' } 1 { 'Sleep' } 2 { 'Hibernate' } 3 { 'Shut down' } 4 { 'Turn off display' } default { "$($s.PowerButton)" } }
    $hib = (powercfg /a | Select-String '^\s*Hibernate\s*$') -ne $null
    Write-Host '--- Sleep -> hibernate (plugged in) ---'
    Write-Host ("Sleep after idle:            {0}" -f $(if ($standby -eq 0) { 'never' } else { "$([math]::Round($standby / 60)) min" }))
    Write-Host ("Hibernate after in sleep:    {0} s" -f $s.HibernateAfter)
    Write-Host ("Power button:                {0}" -f $btn)
    Write-Host ("Hibernate in Start menu:     {0}" -f $(if ($s.ShowHibernate -eq 1) { 'shown' } else { 'hidden' }))
    Write-Host ("Hibernate available:         {0}" -f $hib)
    $ok = $hib -and $s.HibernateAfter -gt 0 -and $s.HibernateAfter -le 300 -and $s.PowerButton -eq 2
    Write-Host ''
    if ($ok) { Write-Host 'OK: sleep ends in hibernate, so Moonlight can wake the PC.' -ForegroundColor Green }
    else     { Write-Host 'NOT SET: the PC can stay in Modern Standby sleep, which Moonlight cannot wake.' -ForegroundColor Yellow }
}

if (-not ($Apply -or $Revert)) {
    Show-Status
    Write-Host ''
    Write-Host 'Run with -Apply (admin terminal) to set it, or -Revert to undo.'
    exit 0
}

if (-not (Test-Admin)) {
    Write-Error 'Run this from an administrator terminal (it changes the power plan and a machine-wide Start menu setting).'
    exit 1
}

if ($Apply) {
    New-Item -ItemType Directory -Force $DataDir | Out-Null
    if (-not (Test-Path $Backup)) {
        Get-State | ConvertTo-Json | Set-Content -Path $Backup -Encoding UTF8
        Write-Host "Saved the original values to $Backup"
    } else {
        Write-Host "Keeping the existing backup at $Backup (the original values)"
    }
    powercfg /setacvalueindex SCHEME_CURRENT $SubSleep $Hibernate $HibernateAfterSeconds
    powercfg /setacvalueindex SCHEME_CURRENT $SubButtons $PowerBtn 2
    powercfg /setactive SCHEME_CURRENT
    if (-not (Test-Path $FlyoutKey)) { New-Item -Path $FlyoutKey -Force | Out-Null }
    Set-ItemProperty -Path $FlyoutKey -Name ShowHibernateOption -Value 1 -Type DWord
    Write-Host "Applied: hibernate $HibernateAfterSeconds s after sleeping, power button = Hibernate, Hibernate shown in Start."
}

if ($Revert) {
    if (-not (Test-Path $Backup)) { Write-Error "No backup found at $Backup; nothing to revert to."; exit 1 }
    $orig = Get-Content $Backup -Raw | ConvertFrom-Json
    if ($null -ne $orig.HibernateAfter) { powercfg /setacvalueindex SCHEME_CURRENT $SubSleep $Hibernate ([int]$orig.HibernateAfter) }
    if ($null -ne $orig.PowerButton)    { powercfg /setacvalueindex SCHEME_CURRENT $SubButtons $PowerBtn ([int]$orig.PowerButton) }
    powercfg /setactive SCHEME_CURRENT
    if ($null -ne $orig.ShowHibernate) { Set-ItemProperty -Path $FlyoutKey -Name ShowHibernateOption -Value ([int]$orig.ShowHibernate) -Type DWord }
    elseif (Test-Path $FlyoutKey)      { Remove-ItemProperty -Path $FlyoutKey -Name ShowHibernateOption -ErrorAction SilentlyContinue }
    Remove-Item $Backup -Force
    Write-Host 'Reverted to the original values.'
}

Write-Host ''
Show-Status
if ($Apply) {
    Write-Host ''
    Write-Host 'Test: Start > Power > Sleep, wait 2 minutes (the PC hibernates after 1), press "Wake PC" in Moonlight, then run check-wake.ps1.'
}
