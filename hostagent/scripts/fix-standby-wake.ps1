<#
.SYNOPSIS
  Let Moonlight (Wake-on-LAN) wake this PC from *sleep*, not just from hibernate.

.DESCRIPTION
  This PC only has Modern Standby (S0 Low Power Idle). Two things stop a magic packet from waking it:
    1. A Group Policy value set by some tweak tool turns "Networking connectivity in Standby" off, so the
       network card disconnects in sleep. This script turns it on for AC power (desktop: DC doesn't matter).
    2. The Realtek driver's hidden setting S0MgcPkt ("wake on magic packet in S0", i.e. Modern Standby) is 0.
       The visible "Wake on Magic Packet" only covers S3/S4/S5, which is why hibernate wakes and sleep doesn't.
       This script sets it to 1 (this restarts the network card: a few seconds without network).

    powershell -ExecutionPolicy Bypass -File fix-standby-wake.ps1            # status only (no admin needed)
    powershell -ExecutionPolicy Bypass -File fix-standby-wake.ps1 -Apply     # admin terminal
    powershell -ExecutionPolicy Bypass -File fix-standby-wake.ps1 -Revert    # admin terminal, restores the backup

  The original values are saved to hostagent\data\standby-wake-backup.json before anything changes.
#>
param([switch]$Apply, [switch]$Revert)
$ErrorActionPreference = 'Stop'

$SubGroup  = 'fea3413e-7e05-4911-9a71-700331f1c294'   # "No subgroup" (SUB_NONE)
$Setting   = 'F15576E8-98B7-4186-B944-EAFA664402D9'   # Networking connectivity in Standby (0 off, 1 on, 2 managed by Windows)
$PolicyKey = "HKLM:\SOFTWARE\Policies\Microsoft\Power\PowerSettings\$Setting"
$DataDir   = Join-Path (Split-Path -Parent $PSScriptRoot) 'data'
$Backup    = Join-Path $DataDir 'standby-wake-backup.json'
$Nic       = 'Ethernet'
$NicKeyword = 'S0MgcPkt'                              # Realtek: wake on magic packet in Modern Standby (0/1)

function Test-Admin {
    ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Get-PolicyValues {
    if (-not (Test-Path $PolicyKey)) { return [pscustomobject]@{ Exists = $false; AC = $null; DC = $null } }
    $p = Get-ItemProperty $PolicyKey
    [pscustomobject]@{ Exists = $true; AC = $p.ACSettingIndex; DC = $p.DCSettingIndex }
}

function Get-NicS0Magic {
    $p = Get-NetAdapterAdvancedProperty -Name $Nic -AllProperties -RegistryKeyword $NicKeyword -ErrorAction SilentlyContinue
    if ($p) { "$($p.RegistryValue)" } else { $null }
}

function Get-AvailableStandby {
    # The lines between "are available" and "are not available" in `powercfg /a`.
    $lines = powercfg /a
    $available = @()
    foreach ($l in $lines) {
        if ($l -match 'not available') { break }
        if ($l -match 'following') { continue }
        if ($l -match 'Standby|Hibernate|Sleep') { $available += $l.Trim() }
    }
    $available
}

function Show-Status {
    $policy = Get-PolicyValues
    $standby = Get-AvailableStandby
    $connected = [bool]($standby | Where-Object { $_ -match 'Network Connected' })
    Write-Host '--- Networking in standby ---'
    if ($policy.Exists) {
        $text = switch ($policy.AC) { 0 { 'Disabled' } 1 { 'Enabled' } 2 { 'Managed by Windows' } default { "$($policy.AC)" } }
        Write-Host "Policy value (AC): $($policy.AC) = $text   (DC: $($policy.DC))"
    } else {
        Write-Host 'Policy value: not set (the power plan decides)'
    }
    Write-Host 'Available sleep states:'
    $standby | ForEach-Object { Write-Host "  $_" }
    Write-Host ''
    $s0 = Get-NicS0Magic
    Write-Host "Realtek wake on magic packet in Modern Standby ($NicKeyword): $(if ($null -eq $s0) { 'not offered by this driver' } else { $s0 })"
    Write-Host ''
    $nicOk = ($null -eq $s0) -or ($s0 -eq '1')
    if ($connected -and $nicOk) {
        Write-Host 'OK: sleep keeps the network connected and the card wakes on a magic packet.' -ForegroundColor Green
    } elseif (-not $connected) {
        Write-Host 'NOT OK: sleep disconnects the network, so only hibernate can be woken by Moonlight.' -ForegroundColor Yellow
    } else {
        Write-Host "NOT OK: the network stays connected in sleep, but the card ignores magic packets there ($NicKeyword = 0)." -ForegroundColor Yellow
    }
    $connected = $connected -and $nicOk

    Write-Host ''
    Write-Host '--- Ethernet wake settings ---'
    Get-NetAdapterAdvancedProperty -Name Ethernet -ErrorAction SilentlyContinue |
        Where-Object { $_.DisplayName -match 'Wake|Energy|Green|Power Saving' } |
        ForEach-Object { Write-Host ("  {0,-28} {1}" -f $_.DisplayName, $_.DisplayValue) }
    $connected
}

if (-not ($Apply -or $Revert)) {
    Show-Status | Out-Null
    Write-Host ''
    Write-Host 'Run with -Apply (admin terminal) to fix, or -Revert to undo.'
    exit 0
}

if (-not (Test-Admin)) {
    Write-Error 'Run this from an administrator terminal (it changes a machine-wide power policy).'
    exit 1
}

if ($Apply) {
    New-Item -ItemType Directory -Force $DataDir | Out-Null
    if (-not (Test-Path $Backup)) {
        Get-PolicyValues | ConvertTo-Json | Set-Content -Path $Backup -Encoding UTF8
        Write-Host "Saved the original values to $Backup"
    } else {
        Write-Host "Keeping the existing backup at $Backup (the original values)"
    }
    # Record the card's original value too (older backups don't have it; it hasn't been changed before).
    $b = Get-Content $Backup -Raw | ConvertFrom-Json
    if (-not ($b.PSObject.Properties.Name -contains 'NicS0MgcPkt')) {
        $b | Add-Member -NotePropertyName NicS0MgcPkt -NotePropertyValue (Get-NicS0Magic)
        $b | ConvertTo-Json | Set-Content -Path $Backup -Encoding UTF8
    }

    # 1. The policy value wins over the power plan, so set it to Enabled on AC.
    #    Never `New-Item -Force` an existing registry key: that recreates it and deletes its other values.
    if (-not (Test-Path $PolicyKey)) { New-Item -Path $PolicyKey -Force | Out-Null }
    Set-ItemProperty -Path $PolicyKey -Name ACSettingIndex -Value 1 -Type DWord
    # Leave the battery (DC) value as it was. An earlier version of this script deleted it; put it back from the backup.
    $orig = Get-Content $Backup -Raw | ConvertFrom-Json
    $dcNow = (Get-ItemProperty $PolicyKey -ErrorAction SilentlyContinue).DCSettingIndex
    if ($null -eq $dcNow -and $orig.Exists -and $null -ne $orig.DC) {
        Set-ItemProperty -Path $PolicyKey -Name DCSettingIndex -Value ([int]$orig.DC) -Type DWord
        Write-Host "Restored the battery (DC) value to $($orig.DC) from the backup."
    }
    # 2. Also set the power plan itself, in case the policy is removed later.
    powercfg /setacvalueindex SCHEME_CURRENT $SubGroup $Setting 1 | Out-Null
    powercfg /setactive SCHEME_CURRENT | Out-Null
    Write-Host 'Applied: Networking connectivity in Standby = Enabled (AC).'

    # 3. Let the Realtek card wake the PC on a magic packet during Modern Standby.
    if ($null -ne (Get-NicS0Magic) -and (Get-NicS0Magic) -ne '1') {
        Write-Host 'Setting the network card to wake on magic packet in Modern Standby (network drops for a few seconds)...'
        Set-NetAdapterAdvancedProperty -Name $Nic -AllProperties -RegistryKeyword $NicKeyword -RegistryValue '1'
        Start-Sleep -Seconds 8
    }
    Write-Host "Applied: $NicKeyword = $(Get-NicS0Magic)."
}

if ($Revert) {
    if (-not (Test-Path $Backup)) { Write-Error "No backup found at $Backup; nothing to revert to."; exit 1 }
    $orig = Get-Content $Backup -Raw | ConvertFrom-Json
    if ($orig.Exists) {
        if (-not (Test-Path $PolicyKey)) { New-Item -Path $PolicyKey -Force | Out-Null }
        if ($null -ne $orig.AC) { Set-ItemProperty -Path $PolicyKey -Name ACSettingIndex -Value ([int]$orig.AC) -Type DWord }
        if ($null -ne $orig.DC) { Set-ItemProperty -Path $PolicyKey -Name DCSettingIndex -Value ([int]$orig.DC) -Type DWord }
    } elseif (Test-Path $PolicyKey) {
        Remove-Item -Path $PolicyKey -Recurse -Force
    }
    powercfg /setacvalueindex SCHEME_CURRENT $SubGroup $Setting $(if ($orig.AC -ne $null) { [int]$orig.AC } else { 2 }) | Out-Null
    powercfg /setactive SCHEME_CURRENT | Out-Null
    if ($orig.PSObject.Properties.Name -contains 'NicS0MgcPkt' -and $null -ne $orig.NicS0MgcPkt -and (Get-NicS0Magic) -ne "$($orig.NicS0MgcPkt)") {
        Set-NetAdapterAdvancedProperty -Name $Nic -AllProperties -RegistryKeyword $NicKeyword -RegistryValue "$($orig.NicS0MgcPkt)"
        Start-Sleep -Seconds 8
    }
    Remove-Item $Backup -Force
    Write-Host 'Reverted to the original values.'
}

Write-Host ''
$ok = Show-Status
if ($Apply -and -not $ok) {
    Write-Host ''
    Write-Host 'Not fully applied yet. Restart the PC once and run this script again (no switches) to check.' -ForegroundColor Yellow
}
if ($Apply -and $ok) {
    Write-Host ''
    Write-Host 'Test: Start > Power > Sleep, wait a minute, press "Wake PC" in Moonlight, then run check-wake.ps1.'
}
