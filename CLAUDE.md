# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

This is gasp 2.0, a Linux broadcast console and streaming station rewritten in **C++20 and Qt 6** from the .NET 1.x app (branch `1.x`). All new work goes in `qt/`, with `gasp.sh`, `packaging/` and `VERSION` belonging to 2.0 too. The 1.x C# tree (`src/`, `plugins/`, `tests/`, `dist/`) is here only as the reference for behaviour and compatibility: read it, do not change it. 1.x fixes belong on the `1.x` branch.

Two programs:

- `gaspd` (`qt/daemon/`, built as the `gaspcore` library plus `main.cpp`): **all** functionality. Capture, players, microphone, mixing and DSP, encoding, the listener server, the music library, settings and the control API.
- `gasp` (`qt/ui/`, Qt Quick): only a client of the control API. It holds no engine state and touches nothing on the machine itself; a remote console must behave like a local one.

## Commands

```bash
./gasp.sh test                                    # build and test; must pass without an audio server
./gasp.sh dev --tone                              # daemon and console, data in ~/.gasp-dev
./gasp.sh package                                 # self-contained archive, built and tested on Ubuntu 22.04
qt/build/test_daemon <testFunctionName>           # one test
GASP_UI_SHOT=/path/shot.png ctest --test-dir qt/build -R ui   # also saves screenshots
```

A push to `main` publishes release `v$(cat VERSION)` if that tag does not exist yet, so bump `VERSION` to release.

Releases are built by `packaging/portable.sh` against Qt 6.8.3 and Ubuntu 22.04 libraries, so do not use APIs newer than those (Qt 6.8, libpipewire 0.3.48, TagLib 1.11).

`gasp.sh` is also the installer shipped in the release archive (`install.sh` there only calls it, because the 1.x updater runs `install.sh`). Test its `install`/`uninstall` only with a throwaway `HOME` and `XDG_RUNTIME_DIR`: the developer has a real gasp installed.

A failed build leaves the old test binaries in place, so check that the build succeeded before trusting `ctest`. New source and QML files must be listed in `qt/CMakeLists.txt`.

## Architecture

- **Control API** (`control_server.cpp`, documented in `docs/control-api.md`): HTTP + JSON + server-sent events, over a Unix socket (same user, no key) or TCP with an API key. The UI's only route to the engine (`ui/daemon_client.*`). The daemon pushes state as events; the UI renders them and sends requests.
- **Listener server** (`http_server.cpp`): a separate public port for streams and the web player. It serves the 1.x web assets from `src/Gasp.Core/Web/Assets`, embedded as Qt resources. It has no management routes. Listeners can only post chat, requests and reactions, handled by `social.*`.
- **Audio**: s16le 44.1 kHz stereo. Sources (`pipewire_source`, `player`) feed a `Station`, which applies EQ, mixes microphone and soundboard with ducking, runs the limiter and processor (`sound.*`), then `encoder` (an ffmpeg child process) and `broadcast_hub`.
- **Ownership**: `Mpris` (in `main.cpp`) feeds other applications' song information to stations. `StationManager` owns the stations, microphone, sound settings, soundboard and `Social` (chat, requests, reactions, history per station). The microphone and soundboard go to the selected station.
- **UI**: `ui/qml/Board.qml` positions draggable cards; each card is its own QML file. `Theme.qml` is a singleton.

## Rules

- **Compatibility with 1.x** (`docs/qt-rewrite-contract.md`): same `~/.gasp` files (profile JSON with PascalCase keys, `library.db`, playlists, `api_keys.json`, `admin.json`, `gasp.lock`). Keep unknown keys when saving. Never test against the real `~/.gasp`; use `--data-dir`.
- **UI parity** with 1.x is the goal; `docs/ui-inventory/` is the checklist. Items marked BROKEN there are 1.x bugs: do not copy them.
- **Audio safety**: never fall back to another input when a chosen app or device disappears (it could put a microphone on air), and keep the microphone closed unless it is live or being monitored.
- **Tests and the session bus**: never let tests or checks read the developer's real media players; use a private `dbus-daemon`.
- **Listener port**: treat every request as hostile. Never expose management operations or file paths there. Show listener text and file tags with `PlainText.qml`; QML `Text` would otherwise interpret markup.
- **Tests with real audio**: use temporary null sinks or virtual sources, unload them afterwards, and do not play through the user's speakers or record their microphone.
- **Docs**: the feature list lives in `README.md` ("What works" / "Not there yet"). Update it, and `docs/control-api.md`, with the change.
