# Game Host Agent — Research & Plan

Working name: **HostAgent** (Windows service + CLI `hostctl` + small web dashboard)
Date: 2026-12-20

## 1. Goal

Turn a Windows PC that is also used locally (dev, gaming) into a well-managed game-streaming host:

- **Power**: wake/sleep, power plans, idle handling
- **Status**: is it streaming, gaming locally, idle; which client is connected
- **Game updates**: what's installed, what needs an update
- **Software updates**: Vibepollo, drivers, winget packages
- **Telemetry**: CPU/GPU power draw, temps, usage, (optionally) wall power, history
- **Mods**: per-game, per-device scripts that fix resolution/settings on launch (e.g. Black Ops 3), written by an AI from a documented contract
- **Hard requirement**: near-zero footprint while the PC is in local use

### Design principle: no AI inside, fully open to outside agents

The app contains **no AI, no LLM calls and no agent runtime**. It is plain, deterministic software.
"AI-friendly" only means it is easy for *your* agents (Claude Code etc.) to read and change from outside:

- **Everything is plain text in one repo:** config (YAML), device profiles, mods (PowerShell scripts), docs.
  No database-only settings, no binary plugin formats, no compile step for mods.
- **Documented contracts:** `AGENTS.md` at the repo root and in `mods/` describe the layout, the
  mod rules and how to test. A human can follow the same docs.
- **Fast feedback without the GUI:** `hostctl` CLI with dry-run, `doctor` checks and a test command,
  so an agent can verify its own change.
- **Hot reload:** the service watches config/mod files, so edits apply without a rebuild or restart.
- **Git-friendly:** small files, stable formatting, so agent changes are reviewable diffs you can revert.

## 2. Research verdict: integrate, don't build from scratch (and don't fork Vibepollo)

No single open-source project does all of this. The pieces exist and are good; what's missing
is the **glue + policy layer** (state awareness, scheduling, profiles, mods, one dashboard).

| Need | Existing piece | Use it how |
|---|---|---|
| Streaming, virtual display, per-client screens | **Vibepollo** (Nonary, GPLv3, fork of Apollo → Sunshine) | Keep as-is. Talk to it via its web API (scoped access tokens) and app prep/undo commands. Never fork — it moves fast. |
| Game library / launch | Vibepollo's built-in **Playnite** + Steam sync | Keep. HostAgent reads Steam `appmanifest_*.acf` directly for install/update state (cheap, no dependency). |
| Hardware sensors (CPU/GPU watts, temps, load) | **LibreHardwareMonitorLib** (MPL-2.0, .NET) | Embed the library in-process. No extra app running. |
| Wall-socket power (true consumption) | Smart plug with local API (e.g. Shelly) | Optional. Software sensors only give CPU package + GPU board power, not whole system. |
| Software updates | **winget** (built in), optionally **UniGetUI** headless (MIT) | Run `winget upgrade` in a maintenance window only. |
| Wake / sleep | Moonlight's WOL **failed on this PC** (see 5.1); UpSnap / a Pi / a smart relay can send the wake | HostAgent owns sleep policy + a wake doctor; a small always-on relay (or hardware button relay) does the waking. |
| Resolution matching (generic) | Vibepollo virtual display; Nonary's **ResolutionAutomation** (for plain Sunshine) | Vibepollo already matches client resolution — mods only need to fix *games* that don't follow it. |
| Monitoring-only alternative | Home Assistant (LHM integration), Beszel | Good if you only wanted graphs; they don't do policy, mods or updates. HostAgent can export to HA later. |

**Licensing note:** HostAgent stays a separate process that talks to Vibepollo over HTTP/commands, so it
is not bound by Vibepollo's GPLv3 and can use any license.

## 3. Architecture

```
            ┌──────────── Moonlight clients (TV, Deck, phone, laptop)
            │
   ┌────────▼─────────┐  prep/undo cmds   ┌─────────────────────────────┐
   │    Vibepollo     │ ────────────────► │ hostctl (CLI, short-lived)  │
   │ (stream host)    │ ◄──── REST ────── │  - mod apply / restore      │
   └──────────────────┘                   └──────────────┬──────────────┘
                                                         │ named pipe
   ┌─────────────────────────────────────────────────────▼──────────────┐
   │ HostAgent service (.NET, BelowNormal priority, EcoQoS)              │
   │  StateMachine: Idle │ LocalUse │ LocalGaming │ Streaming │ Maint.   │
   │  Telemetry (LHM lib, adaptive polling) → SQLite (downsampled)       │
   │  Power policy (power plans, idle sleep)                             │
   │  Update scanner (Steam ACF, winget, Vibepollo/driver versions)      │
   │  Mod runner (profiles × devices)                                    │
   │  HTTP API + static dashboard (localhost / Tailscale only, token)    │
   └─────────────────────────────────────────────────────────────────────┘
```

**Stack recommendation: C# / .NET 9.** LibreHardwareMonitor is a .NET library, Win32 APIs
(power, input idle, EcoQoS, services) are first-class, and a trimmed self-contained service idles
at a few tens of MB. Dashboard = prebuilt static HTML/JS served by Kestrel, so no browser engine
runs unless you open it.

## 4. "Don't eat my PC" design rules

1. **State-driven polling.** `Streaming`: sensors every 2–5 s. `LocalUse`/`LocalGaming`: every 30–60 s or
   paused entirely (configurable). `Idle`: every 15 s.
2. **Process hygiene.** BelowNormal priority, EcoQoS (`SetProcessInformation` power throttling),
   no UI process, no Electron/tray app.
3. **Never interfere with local use.** Updates, scans and mod writes only in `Idle`/`Maintenance`
   (no stream, no game process, no input for N minutes via `GetLastInputInfo`).
4. **Budget is measured.** Built-in self-metrics: HostAgent shows its own CPU %/RAM on the dashboard.
   Target: < 0.5% avg CPU, < 60 MB RAM.
5. **Storage is bounded.** Raw samples 24 h, 1-minute rollups 30 days, hourly forever.

State detection signals: Vibepollo session API (stream active + client), known game process list
(from Steam/Playnite library paths), last-input time, fullscreen app detection.

## 5. Feature specs

### 5.1 Power & wake

**Why Moonlight's Wake-on-LAN failed on this PC (checked 2026-12-20):**
- The PC only has **Modern Standby (S0 Low Power Idle), "Network Disconnected"**. "Connectivity in standby
  is disabled by policy", and classic S3 sleep doesn't exist on this firmware. In sleep, the network card
  is effectively off, so magic packets never arrive. **This is almost certainly the root cause.**
- The Realtek card itself is fine: Wake on Magic Packet ✔, Shutdown Wake-On-Lan ✔, EEE/Green Ethernet off ✔,
  wired at 1 Gbps ✔, armed for wake ✔. Fast Startup is off ✔.
- Also note: magic packets don't cross the internet. Waking from outside the house always needs something
  on the home network to send the packet.

**✅ Proven 2026-12-20: hibernate + magic packet wakes this PC.** `shutdown /h`, then a phone WOL app on home
Wi-Fi sending to MAC `D0:AD:08:DF:DB:00`, broadcast `192.168.7.255`, port 9. The PC resumed from hibernate
(Kernel-Power TargetState 5, boot type 0x2). Windows logs the wake source as "Unknown" after hibernate. That's
normal, because the firmware powers on; a button press logs "Power Button". So the BIOS is already set correctly.
**Default idle policy = hibernate.** Network: 192.168.4.0/22, router 192.168.4.1, PC 192.168.4.148 (DHCP;
reserve it). Verify any future wake with `check-wake.ps1`.

**Root cause of sleep not waking (found 2026-12-20):** Moonlight's own wake works from hibernate, so no Moonlight fork
is needed. Sleep fails because a Group Policy value
(`HKLM\SOFTWARE\Policies\Microsoft\Power\PowerSettings\F15576E8-98B7-4186-B944-EAFA664402D9` = 0) turns off
"Networking connectivity in Standby". Windows reports the NIC as Modern-Standby compliant (`AoAcCompliantNic = true`).
A second blocker showed up after that: with the network connected in sleep, a Moonlight wake still did nothing,
because the Realtek driver's hidden keyword `S0MgcPkt` (wake on magic packet in S0/Modern Standby) is 0.
Even with both enabled, a later test showed sleep still can't be woken (the PC never reaches deep idle, DRIPS,
where Windows arms the NIC), and the first apparent success was a false positive. **Final decision (2026-12-20): sleep
ends in hibernate** via `hostagent\scripts\sleep-to-hibernate.ps1` (applied and verified with Moonlight the same day). The standby-network change below is harmless but no
longer needed. Earlier attempt: enable them with `hostagent\scripts\fix-standby-wake.ps1 -Apply` (reversible with `-Revert`).
Later this becomes `hostctl doctor wake`.

**Hard truth:** while the PC sleeps, nothing on it runs, including this app. Waking it always needs
something *outside* the PC. So the wake feature has three parts:

1. **`hostctl doctor wake`.** Reads every setting above (and BIOS hints such as ErP/"Power on by PCIe"), explains
   what's wrong, and offers fixes that need admin rights. The likely fixes: turn on network connectivity in
   Modern Standby, or **use hibernate instead of sleep**. The card's shutdown-WOL is on, so hibernate
   should wake reliably if the BIOS allows it. Hibernate draws about the same as off and resumes in ~10–20 s.
2. **Wake relay.** A tiny always-on companion on your network that sends the magic packet over Ethernet:
   a router, NAS, Raspberry Pi, or Home Assistant box. It has a phone-friendly "Wake PC" page reachable remotely via
   Tailscale. It ships as part of this project (one small script/container), or use the open-source UpSnap.
3. **Hardware fallback (optional, bulletproof).** A smart relay (e.g. Shelly 1) wired to the motherboard's
   front-panel power-button pins. It "presses the button" and works from full shutdown regardless of
   NIC/BIOS/Windows. Second choice: BIOS "Restore on AC power loss = On" plus toggling a smart plug.

Plus a fourth mode that needs no wake at all:
4. **Efficient idle.** Never sleep; drop to a low-power plan, monitors off, GPU idles. Telemetry shows
   what this costs (idle watts × hours), so you can decide whether it's worth it vs. hibernate.

**Rest of power:**
- Power plan switching: high performance while `Streaming`/`LocalGaming`, balanced otherwise (`powercfg`).
- Idle policy: after N min with no stream, no game and no local input → hibernate / sleep / efficient idle
  (your choice). Replaces Windows' own idle timer so a stream never gets slept mid-session.
- Scheduled wake timers for maintenance windows (e.g. wake at 4 am, run updates, go back to sleep).
- Remote sleep/hibernate/restart endpoints (token-protected).
- Known risk: a Sunshine issue reports hosts failing to wake after sleeping post-stream. Test early.

### 5.2 Status & telemetry
- CPU package W, GPU board W, temps, loads, VRAM, RAM, disk, network, uptime.
- Session log: who streamed what, how long, avg watts → **energy per session and kWh/cost per month**.
- Optional smart plug for real wall power; dashboard shows sensor-sum vs wall when both exist.

### 5.3 Game updates
- Parse Steam `steamapps/libraryfolders.vdf` + `appmanifest_*.acf` → installed games, size, `StateFlags`
  (update required / updating / fully installed), last updated.
- Show "needs update" list; optional "update window" (leave Steam's own scheduled-update setting doing the work).
- Other launchers via Playnite later (it already knows install state).

### 5.4 Software updates
- `winget upgrade` list on a schedule (idle only); allow-list of packages to auto-apply; everything else just reported.
- Vibepollo: compare installed version to GitHub latest release; notify, don't auto-install (it's the stream host).
- GPU driver: report version; notify only.

### 5.5 Mods (per-game × per-device profiles)

The part you point your AI at. Folder layout:

```
mods/
  AGENTS.md              ← the contract an AI reads before writing a mod
  _lib/                  ← helpers: Ini, Json, Xml, Registry, Backup, Log
  devices.yaml           ← device profiles
  bo3/
    mod.yaml             ← manifest
    apply.ps1            ← runs before launch
    restore.ps1          ← runs after exit
    README.md
```

`devices.yaml` — match a client to a profile:

```yaml
devices:
  steamdeck: { match: { width: 1280, height: 800 }, fps: 60, quality: low }
  living-room-tv: { match: { width: 3840, height: 2160 }, fps: 60, hdr: true }
  phone: { match: { aspect: "20:9" }, fps: 60, quality: medium }
  local: { match: { local: true } }      # restore when you sit at the desk
```

`mod.yaml`:

```yaml
id: bo3
game: "Call of Duty: Black Ops III"
steamAppId: 311210
files:
  - "{steamapps}/common/Call of Duty Black Ops III/players/config.ini"
inputs: [width, height, fps, hdr, device, quality]
```

Contract for every mod (enforced by `hostctl`):
- Gets inputs as env vars / parameters: `HOST_CLIENT_WIDTH/HEIGHT/FPS/HDR`, `HOST_DEVICE`, plus the device profile.
- Must back up every file it touches (helper does it) and be fully reversible by `restore`.
- Must be idempotent and finish in < 5 s.
- `hostctl mod test bo3 --device steamdeck --dry-run` prints a diff without writing — the AI's feedback loop.

Wiring into Vibepollo (**global**, not per app; see section 8):
- One **global prep command**: Do `hostctl hook session-start` · Undo `hostctl hook session-end`.
- One **global state command**: `hostctl hook app-state` (logs app status changes for the dashboard).
- `hostctl` reads `APOLLO_CLIENT_NAME`/`APOLLO_CLIENT_UUID` (match `devices.yaml` by name) plus
  `APOLLO_CLIENT_WIDTH/HEIGHT/FPS/HDR`, then applies **every enabled mod** for that device.
- Why at session start rather than per game: games launch *inside* Steam Big Picture, so Vibepollo
  never sees "BO3 launching". Applying all mods at session start means config files are already right
  before any game starts. Session end (and "user is back at the desk") restores the desk profile.
- Prep commands must exit 0 and fast: a failing global prep command **aborts the stream launch**.

**BO3 first mod** (community-documented keys in `players/config.ini`; verify against your own file):
- `WindowSize = "<w>x<h>"`, `FullScreenMode` (0 windowed, 1 fullscreen, 2 fullscreen window),
  `RefreshRate`, `Monitor` (index — important with a virtual display), `MaxFPS`.
- Likely fix: borderless (`2`) at the virtual display's exact resolution, `Monitor` pointed at the
  virtual display, refresh = client FPS; restore your desk values on exit.

## 6. Phased plan

| Phase | Deliverable | Done when |
|---|---|---|
| **0. Spike (1–2 days)** | Answer the open questions below; **prove one wake path works** (hibernate + magic packet, or connected standby) | Written notes; PC wakes on a packet from another LAN device |
| **1. Core agent** ✅ built 2026-12-20 | Logon task (not a service, see AGENTS.md), state machine, LHM telemetry, SQLite, dashboard, self-metrics, `hostctl` + Vibepollo hooks, `AGENTS.md` | Measured 0.03% CPU / ~40 MB private. Still to do: install the task, wire the hooks, run a week |
| **2. Power & wake** | `hostctl doctor wake`, idle policy (hibernate/sleep/efficient idle), power plans, wake relay page, wake timers, session energy | PC goes down when idle and wakes from your phone, home or away |
| **3. Mods** | `hostctl`, mod contract + `mods/AGENTS.md`, helpers, dry-run, BO3 mod, Vibepollo wiring | BO3 launches correctly on 2+ devices and restores at desk |
| **4. Updates** | Steam ACF scanner, winget report + allow-list, Vibepollo/driver version check | Dashboard shows accurate update list |
| **5. Remote & extras** | Tailscale access, notifications, smart plug, Home Assistant export | Optional |

## 7. Open questions (Phase 0). Answers for 1–5 and 7 are in section 8.

1. **Vibepollo API**: exact endpoints for session state + connected client, and token scope names
   (README only says tokens can be scoped down to specific methods; details are in its `docs/` folder).
2. **Client identity in prep commands**: does Vibepollo pass the client's *name/ID* (not just width/height/fps/hdr)?
   If yes, match devices by name; if not, match by resolution fingerprint, or query the session API from `hostctl`.
3. Does Vibepollo's per-client `config_overrides` already cover some per-device needs?
4. Which sensors LHM exposes on your CPU/GPU (vendor-specific names).
5. BO3: which config keys actually fix your scaling problem, and whether the game rewrites config.ini on exit.
6. Your setup: GPU vendor, client devices, launchers besides Steam, remote access outside home?
7. **Wake:** ~~does hibernate + magic packet wake it?~~ **Yes (2026-12-20); Hyper-V doesn't block it.**
   Still open: what's always on at home to send the packet when you're away (router, NAS, Pi, HA box,
   or an old phone/tablet on Wi-Fi)?

## 8. Phase 0 findings (2026-12-20, read from this PC)

### Host
- **Vibepollo 2.18.9**, `C:\Program Files\Apollo`, Windows service `ApolloService` (auto-start), web UI on
  port **47990** (also 47984/47989/48010). Two uninstall entries exist (2.18.9 and 2.18.999.0). Tidy up later.
- GPU **RTX 5080**; desk monitor **Alienware AW2725Q, 3840×2160 @ 144 Hz**. Virtual display drivers installed:
  Sunshine Virtual Display Driver 1.6.5 (in use, `dd_use_sunshine_virtual_display_driver = enabled`) and SudoVDA.
- Vibepollo's Steam and Playnite sync are **off**. Only two apps: *Steam Big Picture* and *XBOX*. Games
  launch from inside Big Picture.
- One paired device. Device records carry `name`, `uuid`, `display_mode`, `allow_sleep`,
  `always_use_virtual_display`, `perm`.

### Hooks into Vibepollo (answers Q2, Q3)
- **Global prep commands** (`global_prep_cmd`) run before/after *any* app; **a failure aborts the launch**.
- **Global state commands** (`global_state_cmd`) run when any app changes state. Per-app versions
  (`prep-cmd`, `state-cmd`) also exist, as do per-app `env` and `config-overrides`.
- Every command gets these environment variables (UI text: "All commands get these environment variables by default"):
  `APOLLO_CLIENT_NAME`, `APOLLO_CLIENT_UUID`, `APOLLO_CLIENT_WIDTH/HEIGHT/FPS/HDR`,
  `APOLLO_CLIENT_RENDER_WIDTH/HEIGHT`, `APOLLO_CLIENT_SCALE_FACTOR`, `APOLLO_CLIENT_AUDIO_CONFIGURATION`,
  `APOLLO_CLIENT_HOST_AUDIO`, `APOLLO_CLIENT_ENABLE_SOPS`, `APOLLO_CLIENT_GCMAP`,
  `APOLLO_APP_ID/NAME/UUID/STATUS`, plus `SUNSHINE_*` equivalents.
  → **Devices can be matched by name**, not guessed from resolution.
- Still unknown: the exact values of `APOLLO_APP_STATUS`. Test by adding a global state command that logs
  its environment to a file (needs a Vibepollo config change).

### Vibepollo API (answers Q1)
- Auth: `/api/auth/login|logout|refresh|status|sessions`, CSRF via `/api/csrf-token`.
- **API tokens**: `/api/tokens`, `/api/token`, `/api/token/routes`. Scopes are a list of `{path, methods[]}`,
  created in the web UI (Clients → API Tokens, with a "Test API Token" button).
- Useful to HostAgent (read-only scope is enough for most):
  - Status: `/api/session/status`, `/api/history/sessions`, `/api/history/sessions/active`, `/api/rtsp/sessions`
  - Clients: `/api/clients/list` (+ `update`, `disconnect`)
  - Apps: `/api/apps`, `/api/apps/launch`, `/api/apps/close`
  - Host: `/api/host/info`, `/api/host/stats`. Gives `cpu_percent`, `cpu_temp_c`, `ram_*`, `gpu_percent`,
    `gpu_encoder_percent`, `gpu_temp_c`, `vram_*`. **No watts.** `/api/hardware-metrics` also exists.
  - Libraries: `/api/steam/games|status|launch|force_sync`, `/api/playnite/*`
  - Versions: `/api/updates/nightly-metadata`; control: `/api/restart`, `/api/quit`
- Consequence for telemetry: use `/api/host/stats` for usage/temps while Vibepollo runs, and
  **LibreHardwareMonitor only for power (watts)**. That's less code and fewer sensors to poll.

### Black Ops 3 (answers Q5)
- Steam app 311210, installed at `D:\SteamLibrary\steamapps\common\Call of Duty Black Ops III`,
  `StateFlags 4` (fully installed), build 24784313, auto-update setting 0.
- `players\config.ini` currently holds **settings saved during a stream**, not your desk's:
  `FullScreenMode = "1"` (exclusive), `WindowSize = "1920x1200"`, `RefreshRate = "60"`, `Monitor = "1"`,
  `WindowX = "-2757"`, `WindowY = "20"`. At the desk there is only one monitor (index 0, 4K@144).
- **Diagnosis:** BO3 saves the last device's resolution, monitor index and position, then reuses them on
  the next device. Exclusive fullscreen at a fixed size on a monitor index that changes when the
  virtual display comes and goes = wrong scaling / wrong screen.
- Also available: `ResolutionPercent` (50–200, render scale), `MaxFPS` (0–1000), `Vsync`,
  `AutoRestoreFullscreen`, `FOV`.
- **BO3 mod plan:**
  - Streaming: `FullScreenMode=2` (fullscreen window, which follows the virtual display),
    `WindowSize=<client W>x<client H>`, `RefreshRate=min(client FPS,240)`,
    `Monitor=<index of the virtual display>`, `WindowX/Y=<that display's origin>`.
  - Desk restore: `FullScreenMode=1` (or 2), `WindowSize=3840x2160`, `RefreshRate=144`, `Monitor=0`, `WindowX/Y=0`.
- Risks to test: which index BO3 gives the virtual display; whether the game rewrites config.ini on exit
  (it will, so restore must run *after* exit); `players\steam_autocloud.vdf` means Steam Cloud syncs this
  folder, so check that Cloud doesn't push an old config.ini back.

### Still open
- Q4: LibreHardwareMonitor power sensors on the RTX 5080 + your CPU (needs LHM installed/run once).
- Q6: client devices you use (names as they appear in Vibepollo), other launchers, away-from-home access.
- Q7: always-on device at home for remote wake.
