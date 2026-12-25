# Home and the companion API (version 1)

Home is the host's own start screen. A client connects once, lands on Home inside
the stream, and picks games there. Changing games keeps the same stream, so the
resolution, display, sound and connection stay as they are.

This page is for the authors of a companion client. For the settings, see
[Home Screen](configuration.md#home-screen).

## How a session works

1. The client connects to the PC and launches one app: Home. The host prepares
   the display for the client's resolution as for any app, then opens Home full
   screen.
2. The user picks a game with a controller, keyboard, mouse or touch. The host
   stops the previous game, if there is one, and starts the new one. The video
   and audio connections are not restarted.
3. When a game exits, the host shows Home again. A game the host cannot track
   does not do this, for example a launcher that starts something else, or a
   program that closes within five seconds. Use the shortcut or the API instead.
4. **Ctrl+Alt+Shift+H** shows Home at any time.

Home needs Microsoft Edge, Chrome or Chromium on the PC. Without one, clients see
the full app list as before.

## Finding Home

Paired HTTPS `/serverinfo` has two extra fields:

| Field | Meaning |
|---|---|
| `GameServerHomeVersion` | `1` when the host has this API. Absent on other hosts. |
| `GameServerHomeAppId` | App ID to launch for Home, or `0` when Home is turned off or cannot run. |

When the ID is not `0`, the companion should connect with `/launch?appid=<ID>`
instead of showing its own library. When it is `0` or absent, use `/applist` as
usual.

For a session that began on Home, `currentgame` and `currentgameuuid` stay Home
whichever game is showing. `/resume`, or `/launch` with the Home ID, reconnects to
it without ending the game.

`home_mode` decides what `/applist` contains: Home only (`only`, the default),
Home with the games (`first`), or the games without Home (`off`). The remote
control entries are always listed when they were before.

### Starting a game directly

`/launch?appid=<id>` with an `id` from the library works for every game, and
`/appasset` serves its cover, whatever `home_mode` hides from `/applist`. The game
gets its own display and stream settings. Such a session is not a Home session:

- When the game exits, the stream ends instead of returning to Home.
- Ctrl+Alt+Shift+H does nothing on the host, but `home` → `show` works.
- After `launch` switches to another game, it becomes a Home session.

## Requests

Use the paired HTTPS port and the client certificate, as for `/launch`. Bodies and
replies are JSON. Requests with an `Origin` header are refused.

| Request | Permission | Purpose |
|---|---|---|
| `GET /gameserver/v1/library` | List, View or Launch | Apps, collections, actions and the session |
| `GET /gameserver/v1/session` | List, View or Launch | What is running now |
| `GET /gameserver/v1/installable?provider=&q=` | List, View or Launch | Owned or Game Pass games that are not installed |
| `GET /gameserver/v1/installs` | List, View or Launch | Downloads in progress |
| `POST /gameserver/v1/launch` | Launch applications | Change to another game: `{"uuid":"…"}` |
| `POST /gameserver/v1/home` | Launch applications | `{"action":"show"}`, `"hide"` or `"quit"` |
| `POST /gameserver/v1/action` | Launch applications | Open something on the PC: `{"id":"game_bar"}` |
| `POST /gameserver/v1/install` | Launch applications | Start an install: `{"provider":"steam","id":"620"}` |

Covers come from the existing `/appasset?appid=<id>`.

`launch` and `home` need a running stream that belongs to the calling device. They
do not start one. To play when nothing is connected, launch Home first and then
call `launch`.

For `home`, `show` brings Home in front and leaves the game running, `hide` puts
it away again, and `quit` ends the game and returns to Home.

### Library

```json
{
  "version": 1,
  "home": {"uuid": "7a4e3f10-52c8-5b6d-9e21-686f6d650001", "available": true},
  "session": {"active": true, "yours": true, "home": true,
              "app": {"uuid": "…", "name": "Hades", "is_home": false}},
  "apps": [{"uuid": "…", "id": "1234", "name": "Hades", "source": "steam",
            "collections": ["Roguelikes"], "cover_version": "…",
            "needs_reconnect": false}],
  "collections": [{"name": "Roguelikes", "apps": ["…"]}],
  "actions": [{"id": "game_bar", "label": "Xbox Game Bar"}],
  "install_providers": ["steam", "xbox"]
}
```

- `source` is `steam`, `xbox`, `lutris`, `playnite` or `custom`.
- `cover_version` changes when the cover does; use it as a cache key.
- When another device is streaming, `session.yours` is `false` and `app` is `null`.
  `app` is also `null` for a moment while one game is being replaced by another.
- `needs_reconnect` is `true` for a game with its own display or stream settings.
  Those are chosen while a stream is being set up, so the game still starts with
  `launch`, but with the session's settings. To apply them, end the session and
  start the game directly (see below).

### Actions

The list is fixed by the host, and only entries in `actions` are accepted. A client
can never send a command. Windows offers `game_bar` (Win+G, which opens the Xbox
menu over the game), `xbox_app`, `steam` (Big Picture) and `settings`. Other
systems offer `steam`. Show whatever the host lists, using its `label`.

### Installing

`installable` returns `{"games":[{"provider","id","name","collections","image_url"}]}`.
`q` filters by name.

`install` answers `202` with `"confirm_on_host": true`. Steam or the Microsoft
Store has opened on the PC and is asking where to put the game. Someone must
confirm there, which the user can do in the stream. Nothing downloads before that.

`installs` returns `{"installs":[{"provider","id","name","state","percent","bytes_done","bytes_total"}]}`.
`percent` is `null` until Steam knows the size. Only Steam reports progress. A
finished game joins the library at the next sync.

### Errors

`{"status": false, "code": "…", "error": "…"}`. `error` is a sentence that can be
shown to the user. Decide by `code`:

| HTTP | `code` | Meaning |
|---|---|---|
| 400 | `unknown_provider`, `invalid_id`, `unknown_action` | The request is not valid for this host |
| 401 | `not_paired` | Pair the device first |
| 403 | `not_permitted` | The device lacks the permission |
| 403 | `not_your_session` | Another device is streaming |
| 403 | `forbidden` | The request came from a browser |
| 404 | `unknown_app`, `unknown_action` | The game or action is not available |
| 409 | `no_session` | Nothing is streaming; launch Home first |
| 500 | `launch_failed` | The game did not start. The stream is back on Home |
| 500 | `internal` | The host failed; see its log |
| 501 | `home_unavailable` | No supported browser on the PC |
| 503 | `busy` | A stream is starting or stopping; try again shortly |
| 503 | `no_desktop` | Nobody is signed in on the PC |

Show a retry button for `busy`; do not retry `launch` on a timeout, because the
first request may have worked. Read `session` to find out.

## What a companion needs

1. One "Connect" button per PC, which launches `GameServerHomeAppId`.
2. An in-stream menu with the library's `actions`, **Show Home**
   (`home` → `show`) and **Quit game** (`home` → `quit`).
3. Optionally, a game switcher in that menu, using `library` and `launch`.
4. Optionally, installs from outside a stream. The store window stays open on the
   PC until someone confirms it.

## The page on the PC

Home itself uses the same functions on the web UI port, under `/api/home/v1/`. The
host opens the browser with a one-time code, which only the PC can exchange for a
token. That token works for these paths only and stops working when the session
ends. A signed-in web UI administrator can call them too.
