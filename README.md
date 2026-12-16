<div align="center">

# 📻 gasp

### Linux Broadcast Console & Streaming Station

**gasp** — *Generic Audio Streaming Platform*. **gaspd** is its headless daemon (the binary and systemd service: `systemctl --user enable gaspd`).

> gaspd is unrelated to GASPD, the stochastic process discovery algorithm.

Capture your desktop audio, add an on-air DJ mic with automatic ducking, run a full auto-DJ library, and broadcast live to the world — from a single studio console or a headless 24/7 daemon.

[![Main Build](https://img.shields.io/github/actions/workflow/status/zombiehausAI/gasp/main-release.yml?branch=main&label=main%20build&logo=github)](https://github.com/zombiehausAI/gasp/actions/workflows/main-release.yml?query=branch%3Amain)
[![Release](https://img.shields.io/github/v/release/zombiehausAI/gasp?color=blue&label=release)](https://github.com/zombiehausAI/gasp/releases)
[![Platform](https://img.shields.io/badge/Platform-Linux-FCC624?logo=linux&logoColor=black)](#prerequisites)
[![Audio](https://img.shields.io/badge/Audio-PipeWire%20%7C%20PulseAudio-4A90D9)](#how-the-audio-works)
[![.NET 10](https://img.shields.io/badge/.NET-10.0-purple?logo=dotnet)](https://dotnet.microsoft.com)
[![License](https://img.shields.io/badge/License-MIT-green)](LICENSE)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/zombiehaus)

<a href="https://github.com/zombiehausAI/gasp/releases/latest">
  <img src="https://img.shields.io/badge/Download-Latest%20Release-0078D4?style=for-the-badge&logo=linux&logoColor=white" alt="Download Latest Release" />
</a>
<a href="https://github.com/zombiehausAI/gasp/releases/latest">
  <img src="https://img.shields.io/badge/Download-Portable%20(.tar.gz)-238636?style=for-the-badge&logo=archive&logoColor=white" alt="Download tar.gz" />
</a>
<a href="https://github.com/zombiehausAI/gasp/actions/workflows/main-release.yml">
  <img src="https://img.shields.io/badge/Build-AppImage%20%2F%20Flatpak-D97706?style=for-the-badge&logo=github&logoColor=white" alt="CI builds" />
</a>

</div>

---

**gasp** is the native Linux port of [Castium](https://github.com/zombiehausAI/Castium). It keeps Castium's studio-console look and feature set, and swaps the Windows plumbing (WASAPI, VB-Cable, SMTC, WPF) for Linux equivalents: PipeWire/PulseAudio virtual sinks, MPRIS2 metadata, and a Photino.Blazor window running on WebKitGTK.

It ships as two programs that share one engine:

| Program | What it is |
|---|---|
| **`gasp`** | The desktop studio console: drag-and-drop cards, VU meters, mixer, library, chat and more. |
| **`gaspd`** | A headless daemon for 24/7 stations. Runs as a systemd user service, no display needed. |

> [!NOTE]
> **Project context**
> - **Solo side project.** gasp is built and maintained by one developer in spare time, so updates happen as time permits. Issues and real-world testing reports are very welcome.
> - **Early software.** Audio stacks, sound servers and drivers vary a lot between Linux setups. What works on one machine may need tweaking on another.
> - **You are responsible for your broadcast.** gasp captures, mixes and encodes audio. You must hold whatever licences and rights apply to the music and speech you transmit.
> - **AI-assisted development.** This application, its plugins and its documentation were created with AI assistance. If you'd rather not use AI-assisted software, please feel free to pass.

---

## Key Features

### 🎚️ Modular Studio Console
- **Drag-and-drop card layout** in resizable columns. Add, collapse, remove and rename cards and columns from **+ Add / Manage Cards**, and your layout is saved per profile.
- **Studio and Equal column modes**, plus UI scale for high-DPI screens.
- **Analog VU needles and calibrated dB meters** for the master bus, microphone and stream output.
- **Synchronized ON AIR / TX indicators** that show when sound is actually flowing to listeners.
- **Venue profiles** you can switch, import and export, each with its own port, mount point and layout.

### 🔌 One-Click Virtual Audio (PipeWire & PulseAudio)
- **Virtual sinks without kernel drivers.** `Setup Virtual Device` creates `gasp_sink` (broadcast bus) and `gasp_mic` (virtual microphone) using `module-null-sink`.
- **Per-app capture.** Pick any audio-producing application and gasp routes it into the broadcast bus while the rest of your desktop stays out of the stream.
- **Works on Wayland and X11**, with PipeWire (via `pipewire-pulse`) or plain PulseAudio.
- **Restore your speakers in one click**, and open your system audio mixer from the console.

### 🎙️ Live Microphone & Voice FX
- **Push-to-Talk and Push-to-Mute** with a big console button and hold-to-talk behaviour.
- **Hear Myself (sidetone)** and **Off-Air Mic Check** to test your mic and voice changers in your headphones without going live.
- **Sidechain ducking** that dips the music when you speak, with broadcast-style attack and release.
- **DSP voice changers** (pitch and formant) with presets, extendable through Lua scripts, JSON chains and plugins.

### 🎛️ Pro DJ Mixer & Full EQ
- **Channel strip** for the music deck and mic: trim, constant-power pan, mid/side stereo width, mute.
- **3-band isolator** with LOW / MID / HIGH kill buttons, plus a bipolar **DJ colour filter** (low-pass to high-pass sweep).
- **10-band ISO graphic EQ** with a live frequency-response curve.
- **Analog soft-clip limiter** and one-click presets (Club, Radio DJ Voice, Rock, Warm Vinyl, Hip-Hop, Lo-Fi and more).

### 🎵 Auto-DJ Player & Music Library
- **Built-in player** with shuffle, repeat, live album art, scrub bar, an Up Next queue and **crossfading** with configurable fades.
- **SQLite library** (WAL mode, differential re-indexing) that stays responsive with very large collections.
- **Studio Library modal** with search, subfolder explorer, playlist import/export (`.m3u`, `.m3u8`, `.json`), jingle injection and a headphone audition deck.
- **Background folder scanning** with live progress, and cover art pickup from folders or embedded tags.
- Plays MP3, WAV, FLAC, M4A, AAC, WMA and AIFF.

### 📻 Live Transcoding & Streaming Server
- **MP3, AAC, Opus and lossless FLAC** encoded on the fly through FFmpeg.
- **Hot-swap codec and bitrate** while on air.
- **Built-in HTTP stream server** with a configurable mount path, `.m3u` / `.pls` playlists and direct URLs for VLC, mobile apps and other players.
- **Multi-station**: run several independent stations from one console and one port, each with its own player, chat, requests and history.

### 🌐 Network & Internet Broadcasting
- **LAN sharing** with copy-ready links, **UPnP port forwarding**, a **local-network-only** private mode, HTTPS and reverse-proxy options, and custom domain or DDNS overrides.
- **Stream relaying**: ingest remote streams from sister stations or guests, with auto-reconnect and health telemetry.

### 🎨 Embedded Web Player & Live Chat
- **Responsive web player** served by gasp itself, with live metadata and album art, a dynamic ambient backdrop, four visualizers, and a full-screen party/TV mode.
- **Anonymous live chat**, **song requests with dedications**, song reactions, live polls, synced lyrics and a station bio and schedule.
- **Themes**: built-in web themes plus your own JSON themes in `~/.gasp/themes/`.
- **Installable as a PWA**, per station.

### 🤖 AI Co-Host & Automation
- **AI DJ banter and station IDs** with local LLM support and offline neural voices (Piper and Kokoro).
- **Event scheduler** for hourly IDs, sweepers and announcements, plus a **silence watchdog** that recovers from dead air.
- **SAM Broadcaster-style cards**: dual decks with crossfader, voice tracking, multi-encoder and relay rack, listener inspector, and rotation rules.

### 🔌 Plugins
- **C# and Python plugins** loaded from `~/.gasp/plugins`, with Python running in isolated worker processes so a crash can't take the broadcast down.
- **Ten reference plugins** in [`plugins/`](plugins/): Discord Notifier, OBS Overlay, Broadcast Logger, Lyrics Ticker, Twitch Bot, Stream Deck Companion, Last.fm Scrobbler, Jingle Sweeper, Stream Archiver and MIDI Controller.
- **Toggle plugins on and off** from the dashboard.

---

## Prerequisites

- A Linux desktop with **PipeWire** (`pipewire-pulse`) or **PulseAudio**
- **FFmpeg**: required for transcoding. If it's missing, gasp shows an in-app guide with the install command for your distro.
- **`pactl`, `parec`, `pacat`** (package `pulseaudio-utils` or `libpulse`)
- **WebKitGTK 4.1**, used by the desktop window
- *Optional:* **`playerctl`** for now-playing metadata. Without it, gasp reads MPRIS2 players directly through `busctl` (included with systemd)
- **`zenity` or `kdialog`**, for the file and folder pickers
- *Optional:* **Python 3** for Python plugins, and **`pavucontrol`** for the "Open Audio Mixer" button

Run `./gasp.sh doctor` to see what's installed and get the install command for your distro.

<details>
<summary><b>Install commands by distro</b></summary>

```bash
# openSUSE
sudo zypper install -y ffmpeg pulseaudio-utils playerctl zenity

# Debian / Ubuntu
sudo apt-get install -y ffmpeg pulseaudio-utils playerctl libwebkit2gtk-4.1-0 zenity

# Fedora
sudo dnf install -y ffmpeg pulseaudio-utils playerctl webkit2gtk4.1 zenity

# Arch
sudo pacman -S --needed ffmpeg libpulse playerctl webkit2gtk-4.1 zenity
```

</details>

---

## Quick Start

```bash
git clone https://github.com/zombiehausAI/gasp.git
cd gasp

./gasp.sh doctor    # check dependencies
./gasp.sh run       # launch the studio console
```

1. **Set up virtual audio.** In the **Audio Routing** card, click **⚡ Setup Virtual Device**.
2. **Pick your source.** Choose the built-in player, or capture a specific application.
3. **Go on air.** Click **Start Broadcasting (Go ON AIR)**.
4. **Share the link.** The web player is at `http://localhost:9696/` and the raw stream at `http://localhost:9696/stream` by default. The **Network & Internet** card shows the LAN and public links.

### Install it

```bash
./gasp.sh install      # builds a release and installs to ~/.local
gasp                   # launch the console
systemctl --user enable --now gaspd    # or run the headless daemon
```

Remove it again with `./gasp.sh uninstall`.

### All commands

| Command | What it does |
|---|---|
| `./gasp.sh build` | Build the whole solution |
| `./gasp.sh test` | Run the unit tests |
| `./gasp.sh run` | Launch the desktop console (`gasp`) |
| `./gasp.sh daemon` | Launch the headless daemon (`gaspd`) |
| `./gasp.sh publish` | Publish self-contained linux-x64 binaries to `dist/` |
| `./gasp.sh install` / `uninstall` | Install or remove from `~/.local` |
| `./gasp.sh doctor` | Check audio tools, FFmpeg and runtime dependencies |

---

## How the Audio Works

```text
 apps / desktop audio ──▶ gasp_sink ──▶ parec ──┐
                                                ├─▶ mixer + ducking ─▶ DSP / EQ ─▶ FFmpeg ─▶ HTTP stream ─▶ listeners
 microphone ──▶ parec ─▶ voice FX ──────────────┤                                              └▶ web player + chat
 auto-DJ library ───────────────────────────────┘
```

gasp talks to your sound server through standard command-line tools (`pactl`, `parec`, `pacat`) instead of native bindings, so the same code works on PipeWire and PulseAudio. Now-playing metadata comes from MPRIS2 over D-Bus.

Everything gasp stores lives in **`~/.gasp/`**: profiles, the SQLite library, themes, voice effects, playlists and plugins.

See [docs/architecture.md](docs/architecture.md) for the full design.

---

## Packaging & Releases

```bash
./build-installer.sh              # tar.gz, AppImage and Flatpak
./build-installer.sh targz        # just the portable tarball
./build-installer.sh appimage     # needs appimagetool
./build-installer.sh flatpak      # needs flatpak-builder
```

Each build runs the tests first, then writes its output to `dist/`. The version comes from the root [`VERSION`](VERSION) file. Pushes to `main` run the [Main Release](.github/workflows/main-release.yml) workflow, which builds, tests and uploads the packages as build artifacts.

---

## Disclaimers

- **As-is warranty.** This software and its documentation are provided "as is", without warranty of any kind. See the [LICENSE](LICENSE).
- **Third-party software and trademarks.** FFmpeg is licensed under the LGPL/GPL ([ffmpeg.org](https://ffmpeg.org)). Linux, PipeWire, PulseAudio and all other product names are the property of their respective owners.

*This project is AI-assisted, by AI for AI.*

## Support

If gasp is useful for your broadcasts or radio projects, consider supporting development:

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/zombiehaus)

## License

MIT. See [LICENSE](LICENSE).
