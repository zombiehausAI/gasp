<div align="center">

<img src="docs/images/banner.webp" alt="gasp: pro internet radio and broadcast studio for Linux" width="100%" />

# 📻 gasp

### Linux Broadcast Console & Streaming Station

**gasp** — *Generic Audio Streaming Platform*. **gaspd** is its headless daemon (the binary and systemd service: `systemctl --user enable gaspd`).

> gaspd is unrelated to GASPD, the stochastic process discovery algorithm.

Capture your desktop audio, add an on-air DJ mic with automatic ducking, run a full auto-DJ library, and broadcast live to the world — from a single studio console or a headless 24/7 daemon.

[![Main Build](https://img.shields.io/github/actions/workflow/status/zombiehausAI/gasp/release.yml?branch=main&label=main%20build&logo=github)](https://github.com/zombiehausAI/gasp/actions/workflows/release.yml?query=branch%3Amain)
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
<a href="https://github.com/zombiehausAI/gasp/actions/workflows/release.yml">
  <img src="https://img.shields.io/badge/Build-tar.gz-D97706?style=for-the-badge&logo=github&logoColor=white" alt="CI builds" />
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

## Screenshots

<p align="center">
  <img src="docs/images/console.webp" alt="The gasp console: multi-input mixer, master VU meters, encoding and broadcast controls" width="100%" />
</p>

*The console: mixer, master VU, encoding and the on-air controls. The same UI runs locally or, through a remote window, on a daemon.*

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

gasp installs **entirely into your home directory** (`~/.local`). No root or `sudo` is needed for gasp itself; only its system dependencies (below) are installed system-wide, by you, with your package manager.

#### 1. Install the system dependencies

You need: `ffmpeg`, `pulseaudio-utils` (`pactl`/`parec`/`pacat`; works with PipeWire too), and WebKitGTK 4.1 for the desktop window. `playerctl`, `zenity`/`kdialog` and `python3` are optional. See [Prerequisites](#prerequisites) for the per-distro commands. The installer checks all of this for you and prints what's missing along with the exact command to run, so you can also skip ahead and fix things afterwards.

#### 2. Download the release

Go to the [Releases page](https://github.com/zombiehausAI/gasp/releases) and download `gasp-vX.Y.Z-linux-x64.tar.gz` (and optionally its `.sha256`). To check the download yourself:

```bash
sha256sum -c gasp-vX.Y.Z-linux-x64.tar.gz.sha256
```

#### 3. Extract and run the installer

```bash
tar -xzf gasp-vX.Y.Z-linux-x64.tar.gz
cd gasp-vX.Y.Z-linux-x64
./install.sh install
```

The installer will:
- report any missing dependencies (it never blocks on them);
- copy the app to `~/.local/share/gasp`;
- link `gasp`, `gaspd` and `gasp-install` into `~/.local/bin`;
- add a desktop entry and icons, so gasp appears in your app menu;
- add a systemd **user** service for the daemon (not enabled until you ask).

If it warns that `~/.local/bin` is not on your `PATH`, add this to your `~/.bashrc` (or shell equivalent) and restart the terminal:

```bash
export PATH="$HOME/.local/bin:$PATH"
```

You don't need to keep the extracted folder afterwards.

#### 4. Run it

```bash
gasp                                    # desktop console (or use the app menu entry)
systemctl --user enable --now gaspd     # headless daemon, starts at login
systemctl --user status gaspd           # check on it
journalctl --user -u gaspd -f           # follow its log
```

Only one of `gasp` / `gaspd` can run at a time; stop the daemon first (`systemctl --user stop gaspd`) if you want the console. To keep the daemon running when you're logged out, run `loginctl enable-linger $USER` once.

Your settings, library and plugins live in `~/.gasp/` and are never touched by installs, updates or a normal uninstall.

#### Managing the install

`gasp-install` is the same script, kept on your `PATH`:

| Command | What it does |
|---|---|
| `gasp-install status` | Installed version, daemon state, whether a newer release exists, dependency check |
| `gasp-install update` | Download and install the newest release (restarts `gaspd` if it was running) |
| `gasp-install update --check` | Only report whether an update exists (exit code 10 = yes) |
| `gasp-install install --version X.Y.Z` | Install a specific release (also repairs a broken install) |
| `gasp-install deps` | Only check system dependencies |
| `gasp-install uninstall` | Remove gasp, keeping `~/.gasp` |
| `gasp-install uninstall --purge` | Remove gasp **and** delete `~/.gasp` (library, profiles, plugins) |

You can also grab just the small standalone `install.sh` from a release and run `./install.sh install`; with no tarball next to it, it downloads and verifies the latest release itself.

#### Updates

The console checks GitHub releases in the background and shows a banner when a newer version exists. Nothing is installed automatically: choose **Download & install** (with a progress bar; the tarball's SHA-256 is verified) or **Later** to dismiss it for that version. You can also update from Settings → Updates, or with `gasp-install update`. After an update, restart gasp to run the new version.

#### Running gaspd and managing it remotely

`gasp` is the console; `gaspd` is the same engine with no window, for a machine that just broadcasts (a server, a Raspberry Pi, a box in a rack). You manage a daemon **from the console**, on the same machine or a different one: the console looks and works exactly the same, because the daemon serves the console's own UI to it.

You don't have to use a daemon at all. Just run `gasp` and it hosts everything itself.

**1. On the daemon's machine**, start it and turn on remote management (it is off by default):

```bash
systemctl --user enable --now gaspd       # run the daemon (starts with your session)
gaspd admin enable --bind 0.0.0.0         # allow other machines (default is this machine only)
gaspd key add "my-laptop"                 # prints an API key, once. Copy it.
systemctl --user restart gaspd            # apply the admin setting
```

Run `loginctl enable-linger $USER` if the daemon should keep running when you're logged out.

**2. On the machine you'll manage it from**, open the console → **Settings → Remote Daemons**, enter a name, the daemon's address (`studio.lan`, `192.168.1.20:9697`, or `https://…`) and the key, and press **Add**. **Open** shows that daemon's console in its own window. Add as many daemons as you like and open several at once, one window each. The same works from a terminal: `gasp connections add Studio studio.lan gasp_…` then `gasp connect Studio`.

<p align="center">
  <img src="docs/images/remote-daemons.webp" alt="Settings, Remote Daemons: a list of saved daemons with Open, Test, Edit and Remove, and a form to add another" width="560" />
</p>

Keys are per person or device: `gaspd key list` shows them (and when each was last used), `gaspd key revoke <name>` removes one. Every connection needs a key, including from the same machine.

If you start `gasp` on a machine where `gaspd` is already running, it opens the daemon's console instead of refusing to start.

**Security.** The remote console sits on its own port (default 9697, separate from the listener stream) and refuses everything without a valid key. Keys are stored only as hashes on the daemon. On a trusted LAN or VPN plain HTTP is workable, but a key sent over plain HTTP can be read by anyone on the network, so the console warns you. For anything else enable HTTPS:

```bash
gaspd admin tls --cert studio.pfx --password '…'      # then restart gaspd
```

A self-signed certificate is fine: the console shows its fingerprint and, once you confirm it matches, pins it (`gasp connections trust <name>`). From then on it only connects while the daemon presents that exact certificate. `gaspd admin status` shows the current settings.

Things that happen "on this computer" behave sensibly in a remote window: file and folder pickers browse the **daemon's** files, links open in **your** browser, and "open folder" shows the path on the daemon instead of opening a file manager there. After an update, **Restart now** restarts the daemon and the window reconnects by itself.

<p align="center">
  <img src="docs/images/file-picker.webp" alt="The in-window folder picker browsing the daemon's own files" width="560" />
</p>

#### Troubleshooting

- **`gasp: command not found`**: `~/.local/bin` isn't on your `PATH` (see step 3).
- **Window doesn't open / WebKit error**: install WebKitGTK 4.1 (`gasp-install deps` shows the command).
- **No audio / capture errors**: install `pulseaudio-utils`, make sure PipeWire-Pulse or PulseAudio is running, then use **Setup Virtual Device** in the Audio Routing card.
- **"already running"**: gasp or gaspd is already running for your user. If it is `gaspd` with the remote console enabled, `gasp` opens its console automatically; otherwise see "Running gaspd" above.
- **Remote window says it can't reach the daemon**: check `gaspd admin status` (enabled? which address?), that the port is reachable from your machine, and that the key still exists in `gaspd key list`.

#### Building from source instead

```bash
git clone https://github.com/zombiehausAI/gasp.git && cd gasp
./gasp.sh install      # builds a release and installs it to ~/.local (same layout as above)
```

Remove it with `./gasp.sh uninstall` (or `gasp-install uninstall`).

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
./build-installer.sh targz        # runs tests, publishes, writes the release tarball + .sha256 to dist/
```

Each build runs the tests first, then writes its output to `dist/`. The version comes from the root [`VERSION`](VERSION) file. To publish a release, bump `VERSION` and push to `main`: the [Release](.github/workflows/release.yml) workflow tests, builds and creates the GitHub release `vX.Y.Z` with the tarball, its `.sha256` and a standalone `install.sh`. Pull requests run [CI](.github/workflows/ci.yml) (build, tests, shellcheck).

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
