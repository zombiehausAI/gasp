<div align="center">

<img src="docs/images/banner.webp" alt="gasp: internet radio and broadcast studio for Linux" width="100%" />

# 📻 gasp 2.0

### A native Linux broadcast console and streaming station, written in C++ and Qt

**gasp** (*Generic Audio Streaming Platform*) is the console. **gaspd** is the daemon that does the broadcasting.

> gaspd is unrelated to GASPD, the stochastic process discovery algorithm.

[![Platform](https://img.shields.io/badge/Platform-Linux-FCC624?logo=linux&logoColor=black)](#requirements)
[![Qt](https://img.shields.io/badge/Qt-6.8%2B-41CD52?logo=qt&logoColor=white)](https://www.qt.io)
[![C++](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)](#build-and-run)
[![Audio](https://img.shields.io/badge/Audio-PipeWire-4A90D9)](#how-it-works)
[![License](https://img.shields.io/badge/License-MIT-green)](LICENSE)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/zombiehaus)

</div>

---

> [!IMPORTANT]
> **2.0 is in development.** It is a rewrite of gasp in C++ and Qt, it is not finished, and it has no release or installer yet.
> For a complete, installable gasp today use **1.x** (.NET): the [`main` branch](https://github.com/zombiehausAI/gasp/tree/main) and its [releases](https://github.com/zombiehausAI/gasp/releases).

**gasp** began as the Linux port of [Castium](https://github.com/zombiehausAI/Castium). Version 2.0 rebuilds it as a native application: a C++ daemon and a Qt Quick console, with no .NET runtime and no web view.

| Program | What it is |
|---|---|
| **`gaspd`** | The engine: capture, mixing, processing, encoding, the listener server and the music library. Runs without a display. |
| **`gasp`** | The console. It only controls a daemon, on the same machine or over the network, so closing it leaves you on air. |

## What works

- **Stations:** up to 16, each with its own mount point, in MP3 or AAC.
- **Sources:** the system mix, one application, an audio device, or the built-in player.
- **Music library:** folders, tags and indexed search, using the same database as 1.x.
- **Player:** queue, crossfade, shuffle, repeat, saved playlists (the same files as 1.x) and local monitoring.
- **Microphone:** push to talk or push to mute, ducking, gain, low cut and hear-myself.
- **Sound:** DJ mixer with 3-band and 10-band EQ, broadcast processor and soundboard.
- **Listeners:** the 1.x web player and direct stream URLs.
- **Console:** cards you can drag, collapse, add and remove; VU meters.
- **Remote control:** a separate management port that needs an API key.

## Not there yet

Installer and releases, systemd service, TLS for remote control, profile switching, Icecast ingest, Opus and FLAC, fade in and out, audition, tag editing, cover art, now-playing information from other applications, chat, reactions, history, song requests, voice effects, AI DJ, scheduler, relaying, themes and plugins. Cards for these show "Not built yet".

Capturing one application follows a single audio stream, so an application with several (such as a browser) is only partly captured.

## Requirements

- Linux with **PipeWire**
- **Qt 6.8+** (Base and Declarative), **libpipewire**, **SQLite** with FTS5, **TagLib 2**
- **CMake**, a **C++20** compiler and `pkg-config`
- At run time: **ffmpeg**, `pw-dump` (part of PipeWire) and `pacat` (for monitoring)

Developed and tried on Arch only:

```bash
sudo pacman -S --needed base-devel cmake qt6-base qt6-declarative pipewire libpulse sqlite taglib ffmpeg
```

## Build and run

```bash
git clone -b qt-rewrite https://github.com/zombiehausAI/gasp.git
cd gasp
cmake -S qt -B qt/build && cmake --build qt/build -j

qt/build/gaspd     # the daemon
qt/build/gasp      # in a second terminal: the console
```

1. In **Station Settings**, choose an audio source.
2. Press **ON AIR**.
3. Listen at `http://localhost:9696/`, or point a player at `http://localhost:9696/stream`.

The daemon starts every station that has a usable source as soon as it launches.

**Alongside 1.x:** both use `~/.gasp`, and only one of them can run on it at a time. To try 2.0 without touching your 1.x settings and library:

```bash
qt/build/gaspd --data-dir /tmp/gasp2 --port 19696
```

`--tone` broadcasts a test tone in place of any captured source.

### Remote control

On the daemon's machine:

```bash
qt/build/gaspd key add my-laptop             # prints the key once
qt/build/gaspd admin enable --bind 0.0.0.0   # then restart gaspd
```

On the other machine:

```bash
GASP_API_KEY=… qt/build/gasp --url http://studio.lan:9697
```

> [!WARNING]
> There is no TLS yet, so the key and everything else crosses the network unencrypted. Use it only on a network you trust, or through a VPN or SSH tunnel. Management is off unless you enable it.

## How it works

```text
 app / device / system mix ─┐
 built-in player ───────────┴─▶ EQ ─▶ + microphone and sounds ─▶ limiter / processor ─▶ ffmpeg ─▶ listeners
```

The daemon captures through PipeWire. The console talks to it over a Unix socket that only your user can open, or over the network with a key. The port listeners use has no management functions.

## Documentation

- [`qt/README.md`](qt/README.md): developing and testing
- [`docs/control-api.md`](docs/control-api.md): the daemon's control API
- [`docs/qt-rewrite-contract.md`](docs/qt-rewrite-contract.md): what 2.0 keeps compatible with 1.x
- [`docs/ui-inventory/`](docs/ui-inventory/): the parity checklist

The 1.x source (`src/`, `plugins/`, `packaging/`) is still in this branch for reference while 2.0 is built.

## Before you broadcast

- **Solo side project.** gasp is built and maintained by one developer in spare time.
- **You are responsible for your broadcast.** You must hold whatever licences and rights apply to the music and speech you transmit.
- **AI-assisted development.** This application and its documentation were created with AI assistance.

---

## Disclaimers

- **As-is warranty.** This software and its documentation are provided "as is", without warranty of any kind. See the [LICENSE](LICENSE).
- **Third-party software and trademarks.** FFmpeg is licensed under the LGPL/GPL ([ffmpeg.org](https://ffmpeg.org)). Qt, Linux, PipeWire and all other product names are the property of their respective owners.

*This project is AI-assisted, by AI for AI.*

## Support

If gasp is useful for your broadcasts or radio projects, consider supporting development:

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/zombiehaus)

## License

MIT. See [LICENSE](LICENSE).
