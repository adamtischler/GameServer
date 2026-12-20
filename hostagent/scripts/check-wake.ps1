# check-wake.ps1: run after the PC wakes, to see what woke it.
# Read-only. Looks at power events from the last few hours.
param([int]$Hours = 3)

$since = (Get-Date).AddHours(-$Hours)

"=== powercfg /lastwake ==="
powercfg /lastwake

"`n=== Sleep/hibernate entries and resumes (Kernel-Power 42 = going down, 107 = resumed) ==="
Get-WinEvent -FilterHashtable @{ LogName = 'System'; ProviderName = 'Microsoft-Windows-Kernel-Power'; Id = 42, 107; StartTime = $since } -ErrorAction SilentlyContinue |
    Select-Object TimeCreated, Id, @{ n = 'Message'; e = { ($_.Message -split "`n")[0] } } |
    Format-Table -AutoSize -Wrap | Out-String -Width 200

"=== Wake source (Power-Troubleshooter event 1) ==="
$wake = Get-WinEvent -FilterHashtable @{ LogName = 'System'; ProviderName = 'Microsoft-Windows-Power-Troubleshooter'; Id = 1; StartTime = $since } -ErrorAction SilentlyContinue
if ($wake) {
    $wake | ForEach-Object { "{0}`n{1}`n" -f $_.TimeCreated, $_.Message }
} else {
    "No wake event in the last $Hours h."
}

"=== Was it a hibernate? (Kernel-Power 42 TargetState 5 = hibernate; Kernel-Boot 27 boot type 0x2 = resumed from hibernate) ==="
$down = Get-WinEvent -FilterHashtable @{ LogName = 'System'; ProviderName = 'Microsoft-Windows-Kernel-Power'; Id = 42; StartTime = $since } -ErrorAction SilentlyContinue | Select-Object -First 1
$targetState = if ($down) { (([xml]$down.ToXml()).Event.EventData.Data | Where-Object Name -eq 'TargetState').'#text' } else { $null }
$boot = Get-WinEvent -FilterHashtable @{ LogName = 'System'; ProviderName = 'Microsoft-Windows-Kernel-Boot'; Id = 27; StartTime = $since } -ErrorAction SilentlyContinue | Select-Object -First 1
$fromHibernate = ($targetState -eq '5') -or ($boot -and $boot.Message -match '0x2')
"TargetState: $targetState   Last boot: $(if ($boot) { $boot.Message } else { 'none' })"

"`n=== Sleep (Modern Standby: Kernel-Power 506 = entering, 507 = exiting, with the reason) ==="
$ms = Get-WinEvent -FilterHashtable @{ LogName = 'System'; ProviderName = 'Microsoft-Windows-Kernel-Power'; Id = 506, 507; StartTime = $since } -ErrorAction SilentlyContinue
$ms | Select-Object -First 8 | ForEach-Object {
    $reason = ([regex]::Match($_.Message, 'Reason:\s*(.+)')).Groups[1].Value.Trim()
    $extra = ''
    if ($_.Id -eq 507) {
        $d = ([xml]$_.ToXml()).Event.EventData.Data
        $extra = "  (network disconnected in sleep: $(($d | Where-Object Name -eq 'DisconnectedStandby').'#text'))"
    }
    "{0}  {1}  {2}{3}" -f $_.TimeCreated, $(if ($_.Id -eq 506) { 'sleep ' } else { 'wake  ' }), $reason, $extra
}
if (-not $ms) { "No Modern Standby sleep in the last $Hours h." }

"`n=== Verdict ==="
$last = $wake | Select-Object -First 1
$lastSleepWake = $ms | Where-Object Id -eq 507 | Select-Object -First 1

# If the most recent wake was from sleep (Modern Standby), judge that one.
if ($lastSleepWake -and (-not $last -or $lastSleepWake.TimeCreated -gt $last.TimeCreated)) {
    # Note: reason code 16777220 is NOT a network wake. It is Windows' internal step from "screen off" to "sleep"
    # (seen 65 ms after entering sleep, 2026-12-20). Modern Standby sleep can't be woken by Moonlight on this PC;
    # sleep-to-hibernate.ps1 makes sleep end in hibernate instead.
    $reason = ([regex]::Match($lastSleepWake.Message, 'Reason:\s*(.+)')).Groups[1].Value.Trim()
    $disconnected = (([xml]$lastSleepWake.ToXml()).Event.EventData.Data | Where-Object Name -eq 'DisconnectedStandby').'#text'
    if ($reason -match 'Network|NIC|LAN|Remote|Wake on|Magic') {
        "PASS: woke from sleep because of the network ($reason). Moonlight can wake this PC from sleep."
    } elseif ($disconnected -eq 'true') {
        "FAIL: woke from sleep by '$reason', and the network was disconnected during sleep. " +
        "Run fix-standby-wake.ps1 -Apply from an admin terminal."
    } else {
        "FAIL: woke from sleep by '$reason'. Moonlight can't wake this PC from Modern Standby sleep; " +
        "run sleep-to-hibernate.ps1 -Apply so sleep ends in hibernate."
    }
    return
}

if (-not $last) {
    "UNKNOWN: no resume recorded. Did the PC actually hibernate, or was it powered on with the button?"
} elseif ($last.Message -match 'Ethernet|GbE|Realtek Gaming') {
    "PASS: woken by the Ethernet adapter (magic packet). WOL works on this PC."
} elseif ($last.Message -match 'Power Button') {
    "FAIL: woken by the power button, not the network. Check BIOS: ErP/Deep Sleep off, Power On by PCI-E/LAN on."
} elseif ($fromHibernate -and $last.Message -match 'Wake Source: Unknown') {
    # From hibernate the firmware powers the board on, so Windows usually can't name the source.
    # Unknown (not 'Power Button') + you sent a packet and didn't touch anything = network wake.
    "PASS (likely): resumed from hibernate with source 'Unknown', which is normal for WOL from hibernate. " +
    "A power-button press would show 'Power Button'. Confirm you didn't touch the PC."
} else {
    "CHECK: woken by something else. See the 'Wake Source' line above."
}
