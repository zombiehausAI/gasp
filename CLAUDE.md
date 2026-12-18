# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

gasp is a Linux broadcast console / streaming station (native port of "Castium"): .NET 10, Photino.Blazor UI (hand-written HTML/CSS ported from Castium, no component library), PipeWire/PulseAudio via `pactl`/`parec`/`pacat`, FFmpeg for transcoding. It ships two executables that share one library:

- `src/Gasp.Core` — all logic (audio DSP, routing/capture, encoders, HTTP stream server, multi-station pipelines, SQLite library, plugin host, embedded web player).
- `src/Gasp.UI` — the console UI as a Razor class library (namespace stays `Gasp.App.UI`): `UI/Pages/Dashboard.razor` (cards rendered inline) plus the modals in `UI/Components`; css/js live in `web/` (hosts link them into their own `wwwroot`). It is hosted in two places.
- `src/Gasp.App` (`gasp`) — Photino.Blazor desktop console hosting that UI in-process with its own engine; also `gasp connect <name>` opens a window on a remote daemon (no engine, no lock).
- `src/Gasp.Daemon` (`gaspd`) — headless daemon (systemd user service) running the same engine. With `gaspd admin enable` it also serves the same UI (Blazor Server, Kestrel) behind API-key auth for remote consoles.

## Commands

Use `./gasp.sh` (wraps `dotnet`):

- `./gasp.sh build` — builds `Gasp.slnx` (Core, Daemon, App, tests only; **plugins are not in the solution**)
- `./gasp.sh test` — runs `tests/Gasp.Tests` (xUnit)
- `./gasp.sh run` / `./gasp.sh daemon` — launch `gasp` / `gaspd`
- `./gasp.sh doctor` — check for dotnet, ffmpeg, pactl/parec/pacat, playerctl, python3
- `./gasp.sh publish` — self-contained linux-x64 into `dist/linux-x64/`
- `./build-installer.sh [targz] [arch]` — runs tests, publishes, packages into `dist/` (version from `VERSION`)

Single test: `dotnet test tests/Gasp.Tests/Gasp.Tests.csproj --filter "FullyQualifiedName~BroadcastHubTests"`

No linter is configured. CI: `.github/workflows/ci.yml` (PRs: build, test, shellcheck) and `release.yml` (push to `main`: installs ffmpeg + pulseaudio-utils, runs `./build-installer.sh targz`, and publishes GitHub release `v$(cat VERSION)` only if that tag doesn't exist yet — bump `VERSION` to release). Tests must pass without a real audio server.

Install/update/status/uninstall live in `packaging/install.sh` (shipped inside the tarball, user-level `~/.local` only). The in-app updater (`Updates/UpdateService`, `UpdateCoordinator`, `UpdateBanner.razor`) reads GitHub releases and expects the assets `gasp-vX.Y.Z-linux-x64.tar.gz` (+ `.sha256`); it extracts and runs that tarball's `install.sh install`. `gasp.sh publish` stamps `VERSION` into the assemblies.

## Architecture notes

- **Console ↔ daemon**: the console UI is hosted by whichever process owns the engine. For a remote daemon, `gasp connect` is just a Photino window loading the daemon's `/_gasp/login?key=…` (so remote == local look and behavior by construction). `ConsoleHostInfo.IsDaemonHosted` tells the UI it is a window onto an engine that must outlive it (Dashboard.Dispose must not stop the broadcast). Anything that touches the machine instead of the engine goes through an abstraction: `IFilePicker` (native dialogs locally, `RemoteFilePicker`/`FilePickerHost` in-UI on a daemon), `gaspHost.open/copy` (JS, runs on the window's side), `OpenFolderOnHost`. New code must not call `Process.Start`/native dialogs directly from UI. Keys: `Admin/ApiKeyStore` (hashed, `~/.gasp/api_keys.json`), `AdminSettings` (`admin.json`), `ConnectionStore` (`connections.json`, with TLS fingerprint pinning). The daemon is published *not* single-file and merged into the console's install folder because it serves `wwwroot/`.

- **Shared DI bootstrap**: `GaspServiceRegistration.AddGaspCoreServices()` registers every service for both `gasp` and `gaspd`; `EnsureUserDataDirectories()` creates `~/.gasp/` (assets, themes, voice_effects, plugins, playlists; also `library.db`, profiles). New services must be registered there to exist in both hosts.
- **Audio path**: apps are routed into a `module-null-sink` virtual device (`gasp_sink`, `gasp_mic`) with `pactl move-sink-input`, captured with `parec` (`ProcessLoopbackCapture`, `MicrophoneCaptureService`), mixed/ducked (`AudioDuckingMixer`, `DualDeckMixerService`), processed (`BroadcastSoundProcessor`, `VoiceChangerProcessor`), then encoded by `MultiFormatTranscoder` (FFmpeg-backed encoders in `Encoding/`) and fanned out via `BroadcastHub` to HTTP clients (`HttpStreamServer`, `ClientConnectionWorker`, `PreRollBuffer`). Everything shells out to external binaries rather than using native bindings.
- **Multi-station**: `MultiStationManager` owns multiple `StationPipeline`s (each with its own hub, mixer, transcoder, player, chat/history/reaction services); one is primary.
- **Metadata**: now-playing comes from MPRIS2 over D-Bus (`MprisMetadataService`, via `dbus-send`/`playerctl`).
- **Plugins**: `PluginLoader` implements `IGaspHost` (exposes Broadcast, Metadata, ProfileManager, SongRequests, AudioMixer) and loads C# `IGaspPlugin` assemblies and Python plugins (`PythonPlugin`, `Plugins/gasp.py`) from `~/.gasp/plugins`. Plugins in `plugins/*` are separate csprojs referencing Gasp.Core (`Private=false`); build each individually. Plugins can add UI cards via `IUiExtension`.
- **Web player**: the listener page is embedded from `src/Gasp.Core/Web/Assets` (`EmbeddedWebPlayer.cs`), separate from the desktop UI's `Gasp.App/wwwroot`.
- Scripting/DSP extension points: `LuaScriptProvider` (KeraLua), `JsonChainProvider`, `IVoiceChangerProvider`.

## Repo notes

- `dist/` contains staged build output (some tracked in git); don't hand-edit it, and avoid committing regenerated binaries unintentionally.
- Packaging templates live in `packaging/` (`__EXEC_PATH__` placeholder is substituted by install scripts).
- Further design details: `docs/architecture.md`.
