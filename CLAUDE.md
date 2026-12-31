# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

This is the `qt-rewrite` branch: gasp 2.0, a Linux broadcast console and streaming station rewritten in **C++20 and Qt 6** from the .NET 1.x app on `main`. All new work goes in `qt/`. The 1.x C# tree (`src/`, `plugins/`, `tests/`, `packaging/`, `gasp.sh`, `dist/`) is here only as the reference for behaviour and compatibility: read it, do not change it. 1.x fixes belong on `main`.

Two programs:

- `gaspd` (`qt/daemon/`, built as the `gaspcore` library plus `main.cpp`): **all** functionality. Capture, players, microphone, mixing and DSP, encoding, the listener server, the music library, settings and the control API.
- `gasp` (`qt/ui/`, Qt Quick): only a client of the control API. It holds no engine state and touches nothing on the machine itself; a remote console must behave like a local one.

## Commands

```bash
cmake -S qt -B qt/build && cmake --build qt/build -j
ctest --test-dir qt/build --output-on-failure     # must pass without an audio server
qt/build/test_daemon <testFunctionName>           # one test
GASP_UI_SHOT=/path/shot.png ctest --test-dir qt/build -R ui   # also saves screenshots
qt/build/gaspd --data-dir /tmp/gasp2 --port 19696  # add --tone for a test tone
```

A failed build leaves the old test binaries in place, so check that the build succeeded before trusting `ctest`. New source and QML files must be listed in `qt/CMakeLists.txt`.

## Architecture

- **Control API** (`control_server.cpp`, documented in `docs/control-api.md`): HTTP + JSON + server-sent events, over a Unix socket (same user, no key) or TCP with an API key. The UI's only route to the engine (`ui/daemon_client.*`). The daemon pushes state as events; the UI renders them and sends requests.
- **Listener server** (`http_server.cpp`): a separate public port for streams and the web player. It serves the 1.x web assets from `src/Gasp.Core/Web/Assets`, embedded as Qt resources. It has no management routes.
- **Audio**: s16le 44.1 kHz stereo. Sources (`pipewire_source`, `player`) feed a `Station`, which applies EQ, mixes microphone and soundboard with ducking, runs the limiter and processor (`sound.*`), then `encoder` (an ffmpeg child process) and `broadcast_hub`.
- **Ownership**: `StationManager` owns the stations, microphone, sound settings and soundboard. The microphone and soundboard go to the selected station.
- **UI**: `ui/qml/Board.qml` positions draggable cards; each card is its own QML file. `Theme.qml` is a singleton.

## Rules

- **Compatibility with 1.x** (`docs/qt-rewrite-contract.md`): same `~/.gasp` files (profile JSON with PascalCase keys, `library.db`, playlists, `api_keys.json`, `admin.json`, `gasp.lock`). Keep unknown keys when saving. Never test against the real `~/.gasp`; use `--data-dir`.
- **UI parity** with 1.x is the goal; `docs/ui-inventory/` is the checklist. Items marked BROKEN there are 1.x bugs: do not copy them.
- **Audio safety**: never fall back to another input when a chosen app or device disappears (it could put a microphone on air), and keep the microphone closed unless it is live or being monitored.
- **Listener port**: treat every request as hostile. Never expose management operations or file paths there.
- **Tests with real audio**: use temporary null sinks or virtual sources, unload them afterwards, and do not play through the user's speakers or record their microphone.
- **Docs**: the feature list lives in `README.md` ("What works" / "Not there yet"). Update it, and `docs/control-api.md`, with the change.
