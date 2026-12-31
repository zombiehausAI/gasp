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
> **2.0 is in development.** It is a rewrite of gasp in C++ and Qt, it is not finished, and it has no full release yet. Each change is published as a test build on the [releases page](https://github.com/zombiehausAI/gasp/releases) (marked *Pre-release*, the last five are kept): unpack one and run `./install.sh install`.
> For a complete, installable gasp today use **1.x** (.NET): the [`main` branch](https://github.com/zombiehausAI/gasp/tree/main) and its [releases](https://github.com/zombiehausAI/gasp/releases).

**gasp** began as the Linux port of [Castium](https://github.com/zombiehausAI/Castium). Version 2.0 rebuilds it as a native application: a C++ daemon and a Qt Quick console, with no .NET runtime and no web view.

| Program | What it is |
|---|---|
| **`gaspd`** | The engine: capture, mixing, processing, encoding, the listener server and the music library. Runs without a display. |
| **`gasp`** | The console. It only controls a daemon, on the same machine or over the network, so closing it leaves you on air. |

## What works

- **Stations:** up to 256, each with its own mount point, broadcasting in MP3, AAC, Opus, Vorbis, FLAC, WAV, MP2, AC-3, E-AC-3, DTS, Speex or WavPack. The last six play in VLC or mpv but not in most browsers.
- **Sources:** the system mix, one application, an audio device, or the built-in player.
- **Music library:** folders, tags and indexed search, using the same database as 1.x.
- **Player:** queue, crossfade, fade in and out, shuffle, repeat, saved playlists (the same files as 1.x) and local monitoring.
- **Cue and cover art:** preview a track on the daemon's speakers, change how a queued track is announced (the file is not edited), and show cover art in the console and web player, including the covers other applications publish.
- **Dynamic theming:** optionally, the console and web player take their accent colour and tint from the cover on air (Branding card, off by default).
- **Profiles:** switch, copy and delete. Switching interrupts any station that is on air.
- **Microphone:** push to talk or push to mute, ducking, gain, low cut and hear-myself.
- **Sound:** DJ mixer with 3-band and 10-band EQ, broadcast processor and soundboard.
- **Listeners:** the 1.x web player and direct stream URLs.
- **Audience:** live chat with bans, blocked and assigned nicknames and an emoji picker, polls (one vote each), song requests, reactions and recently played songs.
- **Now playing:** from the built-in player, or from media players and browsers (MPRIS) for stations capturing an application or the system mix, with play, pause and skip. A station capturing one application only ever shows that application's song.
- **Console:** cards you can drag, collapse, add and remove; two to six columns with names and width presets; VU meters.
- **Themes:** the eleven 1.x themes and your own from `~/.gasp/themes`, for the web player and the console.
- **Remote control:** a separate management port that needs an API key, over TLS, with saved connections in the console (`gasp connect <name>`).
- **A DJ from elsewhere:** set a station's source to Icecast ingest and give the DJ the server, port, mount and password shown in Station Settings. BUTT, Mixxx and FFmpeg work as they do with Icecast 2. The password goes over plain HTTP, so use a network you trust, a VPN, or a TLS proxy.
- **Automation:** a dead-air watchdog that restarts a stopped player or sounds an alarm, and a scheduler that plays sounds, posts in the chat, switches themes or starts polls by the clock.
- **Relaying:** mix up to eight remote audio streams into a station, with volume, mute, fade-in, a private headphone cue, and a hand-off that gives the programme to your guests. A remote gasp station’s track titles are passed on.
- **Gasp virtual sink:** in the Multi-Input Audio Mixer card, create `gasp_sink`, send applications into it and broadcast only those. Needs `pactl`.
- **Channels and network:** choose which station is the main one; LAN, internet and player addresses; a port mapping on your router (UPnP, off unless switched on or already set in your profile); and an option to serve only your own network.
- **Rotation and voice tracks:** fill category bins and queue an hour from a clock wheel with artist and song separation; record a link off air and play it next.
- **Voice effects:** the six built-in voices, and your own JSON effect chains in `~/.gasp/voice_effects`.
- **Python plugins:** files or folders in `~/.gasp/plugins`, using `gasp.py` as in 1.x, with the system’s `python3` (or the folder’s `.venv`). They run with your rights, so add only ones you trust. C# plugins from 1.x do not load.
- **Profiles:** export to a file and import on another machine. The file can contain passwords.
- **Listeners:** who is connected, for how long, with a button to disconnect them.

## Not there yet

A full release, AI DJ, the relay green room and raw pass-through relaying, and Lua voice effects. Cards for unbuilt features show "Not built yet".

Capturing one application follows a single audio stream, so an application with several (such as a browser) is only partly captured.

## Requirements for building from source

- Linux with **PipeWire**
- **Qt 6.8+** (Base and Declarative), **libpipewire**, **SQLite** with FTS5, **TagLib**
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
./gasp.sh dev      # build, start a daemon and open the console
```

1. In **Station Settings**, choose an audio source.
2. Press **ON AIR**.
3. Listen at `http://localhost:19696/`.

`dev` keeps its data in `~/.gasp-dev` and uses port 19696, so it runs beside an installed gasp without touching its settings or library. `./gasp.sh dev --tone` broadcasts a test tone in place of any captured source.

## Install

```bash
./gasp.sh install      # build and install into ~/.local; from a release archive: ./gasp.sh install
gaspctl run            # open the console (also in your application menu)
```

| Command | What it does |
|---|---|
| `gaspctl status` | What is installed and running |
| `gaspctl start`, `stop`, `restart` | The background daemon; starting it puts your stations on air |
| `gaspctl enable`, `disable` | Start the daemon at login, or not |
| `gaspctl logs` | Follow the daemon's log |
| `gaspctl update` | Install the newest release |
| `gaspctl uninstall` | Remove gasp; your data in `~/.gasp` stays unless you add `--purge` |

Opening the console starts the daemon off air if it is not running. An installed gasp uses `~/.gasp` and port 9696. Installing 2.0 over 1.x asks first.

The release archive is self-contained: it brings Qt, FFmpeg and its other libraries. It needs x86-64 Linux with glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36 or later), PipeWire, and for the console an ordinary desktop. `gaspctl doctor` lists anything missing. `./gasp.sh package` builds it on any distribution, inside its own Ubuntu 22.04 (about 2 GB, kept in `~/.cache/gasp-portable`).

### Remote control

On the daemon's machine:

```bash
gaspctl key add my-laptop             # prints the key once
gaspctl admin tls                     # makes a certificate, shows its fingerprint
gaspctl admin enable --bind 0.0.0.0   # then: gaspctl restart
```

On the other machine:

Open **🖧 Remote** in the console, add the address (`https://studio.lan:9697`) and key, press **Test**, compare the fingerprint and trust it. After that **Open** (or `gasp connect <name>`) manages that daemon in its own window.

> [!WARNING]
> Turn TLS on (`gaspctl admin tls`, then restart) before reaching a daemon over a network: without it the API key and everything else crosses unencrypted. `gaspctl admin status` shows the certificate fingerprint to compare when the console asks you to trust it. Management is off unless you enable it.

## How it works

```text
 app / device / system mix ─┐
 built-in player ───────────┴─▶ EQ ─▶ + microphone and sounds ─▶ limiter / processor ─▶ ffmpeg ─▶ listeners
```

The daemon captures through PipeWire. The console talks to it over a Unix socket that only your user can open, or over the network with a key. The port listeners use has no management functions.

The only things listeners can send there are chat messages, song requests and reactions, each small and rate limited. They are told apart by address, so people behind one router share limits, one vote per song and a ban. Behind a reverse proxy or tunnel on the same machine, the proxy must send `X-Forwarded-For`, or all listeners count as one. A player page hosted on another web site cannot post.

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
