# Developing this fork on this PC

Two loops: a **fast one for UI changes** (no build, hot reload) and a **slower one for host (C++) changes**.
Both leave the installed GameServer (`ApolloService`, `C:\Program Files\Apollo`) alone.

| What | Where | Ports | Config / login |
|---|---|---|---|
| Installed GameServer (the real one) | `C:\Program Files\Apollo` | 47984-48010, web UI https://localhost:47990 | `C:\Program Files\Apollo\config`, your normal login |
| **Dev host** = our build | `build\sunshine.exe` | 57984-58010, web UI https://localhost:57990 | `build\config` (git-ignored); **its own login**: test login in `build\config\dev-login.txt`, or set yours with `dev\host.ps1 login` |
| **UI dev server** (Vite, hot reload) | `src_assets\common\assets\web` | http://127.0.0.1:5174/v2/ (-> dev host), :5173 (-> installed) | uses the backend's login |

## UI changes (seconds per iteration)

```powershell
powershell -ExecutionPolicy Bypass -File dev\host.ps1 start          # once: our build in the background
powershell -ExecutionPolicy Bypass -File dev\ui.ps1 -Backend dev     # leave running; open http://127.0.0.1:5174/v2/
```

Edit anything under `src_assets\common\assets\web` (`views\*.vue`, `components\`, `styles\`): the browser updates on save,
without a reload, and you stay signed in. Text lives in `public\assets\locale\ui\en.json` (fetched at runtime: reload the page
after editing it). `dev\ui.ps1` alone (no `-Backend`) shows your changes against the installed GameServer's real data instead.

In the Claude desktop app the same server is in the browser pane as `vibepollo-ui-dev` / `vibepollo-ui-installed`
(`.claude\launch.json`, local only), so Claude can make a change and screenshot it while you look.

When you like a change, the dev host can serve the built version itself: `dev\build.ps1 -WebOnly`, then reload https://localhost:57990.

## Host (C++) changes

```powershell
powershell -ExecutionPolicy Bypass -File dev\build.ps1                # incremental build; stops/restarts the dev host around it
powershell -ExecutionPolicy Bypass -File dev\host.ps1 log             # follow the dev host's log
powershell -ExecutionPolicy Bypass -File dev\host.ps1 stop
```

## Notes

- The dev host runs **without admin on purpose**: then it can't change the shared virtual display driver or NVIDIA profile
  settings the installed service uses. Its log shows "access denied (5)" and audio/YUV444 errors at startup; that's expected.
- Streaming from the dev host while the installed service runs is untested (same display and input drivers). To test
  streaming with our build, stop `ApolloService` first (admin), run the dev host, pair Moonlight with "GameServer-Dev".
- The fork is based on upstream `master` (stable 2.18.9, same as installed). The "2.24.x is available" banner refers to
  upstream's pre-release `canary` branch.
- One-time setup that `dev\build.ps1` relies on (already done): MSYS2 UCRT64 at `C:\msys64` with GCC, CMake and Ninja; Node at
  `C:\Program Files\nodejs`; .NET SDK; and this configure, run in the UCRT64 shell from the repo root:

  ```bash
  export PATH='/c/Program Files/nodejs':"$PATH"
  cmake -B build -G Ninja -S . -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=OFF -DBUILD_DOCS=OFF \
    -DSUNSHINE_ENABLE_WEBRTC=OFF -DBUILD_SUNSHINE_VIRTUAL_DISPLAY_DRIVER=OFF -DBUILD_VIRTUALDISPLAY_PROBE=OFF \
    -DBUILD_VIRTUALDISPLAY_TOOLS=OFF -DBUILD_VIRTUALDISPLAY_VULKAN_LAYER=OFF \
    -DSUNSHINE_DOTNET_EXECUTABLE='C:/Program Files/dotnet/dotnet.exe' \
    -DSUNSHINE_NPM_EXECUTABLE='C:/Program Files/nodejs/npm.cmd' -DSUNSHINE_ASSETS_DIR=assets \
    -DSUNSHINE_PUBLISHER_NAME=adamtischler -DSUNSHINE_PUBLISHER_WEBSITE=https://github.com/adamtischler/Vibepollo \
    -DSUNSHINE_PUBLISHER_ISSUE_URL=https://github.com/adamtischler/Vibepollo/issues
  ```
