# HostAgent

Turns this Windows PC into a managed game-streaming host alongside GameServer (our fork of Vibepollo):
state detection (idle / local use / local gaming / streaming), CPU+GPU power and energy history,
stream session log, and hooks for GameServer. It runs at below-normal priority with EcoQoS and measured
~0.03% CPU and ~40 MB. No AI inside; see [AGENTS.md](AGENTS.md) for how it's built and how to change it.

## Setup

1. Build: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1`
2. Install the logon task (from an **administrator** terminal, so CPU power/temps work):
   `dist\hostctl.exe install`
3. Wire up GameServer: run `dist\hostctl.exe gameserver` and paste the four commands it prints into the
   GameServer web UI (global Command Preparations + State Commands).
4. Dashboard: http://127.0.0.1:47800/ (or `dist\hostctl.exe open`)

Plan and research: [docs/PLAN.md](docs/PLAN.md).
