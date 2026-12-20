# AGENTS.md: how to work on HostAgent

Read this before changing anything. It applies equally to AI agents and humans.
HostAgent itself contains **no AI**. It's plain, deterministic software that's easy to change from outside.

## What it is

A low-footprint Windows background app that turns a desktop PC into a managed game-streaming host.
It lives in `hostagent/` inside **GameServer**, our fork of Vibepollo (`adamtischler/GameServer`, upstream `Nonary/Vibepollo`).
The plan is "fork + bundle": GameServer (C++) gets the stream-host and web-UI changes, and HostAgent (.NET) is
installed and launched with it as a companion. Keep the two talking over HTTP/hooks so upstream Vibepollo
updates stay mergeable. All paths below are relative to `hostagent/`. Full plan and research: `docs/PLAN.md`.

## Layout

```
config/hostagent.yaml        all settings (hot-reloaded; a broken file is ignored, last good config stays)
src/HostAgent.Core/          pure logic, no Windows APIs, fully unit-tested
  Config/                    AgentConfig (defaults + clamping), ConfigLoader, AgentPaths (where files live)
  State/HostState.cs         Idle / LocalUse / LocalGaming / Streaming + the priority rules
  Hooks/                     HookEvent (stream-host env vars -> event), StreamTracker
  Telemetry/Sample.cs        readings + EnergyMath (Wh, gap-capped)
  Storage/Store.cs           SQLite schema, writes, rollups, queries
  Games/SteamLibraries.cs    Steam library parsing, exe -> game name
src/HostAgent/               the background app (WinExe, ASP.NET Core minimal API on loopback)
  Runtime/AgentLoop.cs       THE loop: signals -> state -> sensors -> storage (only periodic work in the app)
  Signals/GameDetector.cs    running-game detection (cached per PID)
  Sensors/LhmSensors.cs      LibreHardwareMonitorLib wrapper (CPU/GPU/RAM only)
  Win32/Native.cs            all P/Invoke (input idle, process path, EcoQoS)
  Api/Endpoints.cs           every HTTP endpoint
  wwwroot/                   dashboard: plain HTML/CSS/JS, no build step
src/hostctl/Program.cs       CLI: status, sensors, hooks for GameServer, install/uninstall
tests/HostAgent.Tests/       xUnit tests for HostAgent.Core
scripts/build.ps1            publish both exes into dist/ (stops/restarts a running agent)
scripts/check-wake.ps1       after a wake: what woke the PC (proven: hibernate + magic packet)
data/                        runtime only, git-ignored: hostagent.db, logs/
```

## Commands

```powershell
dotnet build HostAgent.slnx
dotnet test HostAgent.slnx
powershell -ExecutionPolicy Bypass -File scripts\build.ps1   # -> dist\HostAgent.exe, dist\hostctl.exe
dist\hostctl.exe status          # state, power, stream, agent cost
dist\hostctl.exe sensors         # every sensor + value (check names before changing LhmSensors)
dist\hostctl.exe start | stop    # run without the logon task
dist\hostctl.exe gameserver      # the exact hook commands to paste into GameServer
```

Logs: `data\logs\agent-YYYYMMDD.log`. Hook calls that couldn't reach the agent: `data\logs\hooks-undelivered.log`.

## Rules (don't break these)

1. **Footprint budget:** average < 0.5% CPU and < 60 MB private memory (measured 0.03% / ~40 MB).
   Every change that adds periodic work goes into `AgentLoop` and respects the per-state interval.
   No new timers, threads, polling loops or always-on UI. After changes, run the agent for a minute and check
   `hostctl status` ("Agent" line) or the dashboard's "HostAgent itself" tile.
2. **Never interfere with local use.** Anything heavy (updates, scans, file rewrites) runs only in `Idle`.
3. **Hooks never fail.** `hostctl hook ...` is a GameServer *global prep command*; a non-zero exit aborts the stream.
   It must exit 0 within ~1.5 s no matter what.
4. **Loopback only.** The API has no authentication because it binds to 127.0.0.1. Exposing it on the network
   requires adding token auth first.
5. **Logic goes in Core with a test.** Windows-specific code stays thin (`Win32/`, `Signals/`, `Sensors/`).
6. **Config:** new settings get a default in `AgentConfig`, clamping in `Normalize()`, a commented entry in
   `config/hostagent.yaml`, and a test in `ConfigTests`.
7. **Storage:** schema changes are additive (`CREATE TABLE IF NOT EXISTS`, new nullable columns), and they need a `StoreTests` case.

## Facts about this PC (verified 2026-12-20)

- Vibepollo 2.18.9 at `C:\Program Files\Apollo`, service `ApolloService`, web UI https://localhost:47990,
  process name `sunshine`. Its commands get `APOLLO_CLIENT_NAME/UUID/WIDTH/HEIGHT/FPS/HDR`,
  `APOLLO_APP_NAME/UUID/STATUS` (status values seen in the binary: RESUMING, PAUSING, TERMINATING).
- Hook mapping: global prep Do/Undo -> `hook start`/`hook stop`; global state Do/Undo -> `hook resume`/`hook pause`.
- i7-14700F + RTX 5080. CPU power/temps need admin (PawnIO driver is installed); GPU sensors work without admin.
  The GPU power sensor is named `GPU Package`.
- Steam libraries: `C:\Program Files (x86)\Steam`, `D:\SteamLibrary`.
- Wake: **hibernate + magic packet works**, including from Moonlight (MAC D0:AD:08:DF:DB:00), so Moonlight itself is fine.
  Sleep is Modern Standby only, and a Group Policy value
  (`HKLM\SOFTWARE\Policies\Microsoft\Power\PowerSettings\F15576E8-98B7-4186-B944-EAFA664402D9`, AC/DC = 0,
  set by some tweak tool) disables networking in standby, so sleep can't be woken. The NIC is AoAc-compliant.
  Second blocker: the Realtek driver's hidden keyword `S0MgcPkt` (wake on magic packet in Modern Standby) is 0;
  the visible "Wake on Magic Packet" only covers S3/S4/S5. A driver update may reset it.
  Even with both fixed, Moonlight can NOT wake the PC from sleep (tested 2026-12-20): the PC never reaches deep idle
  (`DripsResidencyInUs = 0`), and Windows only arms the NIC for magic packets there. Kernel-Power reason `16777220`
  is just the internal screen-off -> sleep step, not a network wake.
  **Decision: sleep ends in hibernate.** `scripts\sleep-to-hibernate.ps1 -Apply` / `-Revert` (admin): hibernate 60 s
  after sleeping (Modern Standby counts HIBERNATEIDLE from sleep entry), power button = Hibernate, Hibernate in Start.
  Applied and verified 2026-12-20: sleep 12:07:28 -> hibernate 12:08:29 (exactly 60 s) -> Moonlight woke it, resumed
  12:08:57. After a hibernate resume Windows logs a Modern Standby exit labelled "Power Button"; that is normal.
  Fix/undo: `scripts\fix-standby-wake.ps1 -Apply` / `-Revert` (admin). Verify a wake: `scripts\check-wake.ps1`.

## Why it's a logon task, not a Windows service

A service runs in session 0 and can't see keyboard/mouse idle time (`GetLastInputInfo`) or the user's desktop.
`hostctl install` registers a Task Scheduler logon task with highest privileges, which gives the same session as
the user plus admin rights for CPU sensors, with no UAC prompt. GameServer needs a logged-in session anyway.
