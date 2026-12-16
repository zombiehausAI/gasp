# gasp Architecture & Linux Audio Design

## 1. Components
- **Gasp.Core**: Shared library containing all audio DSP, encoding, HTTP streaming, SQLite library indexing, configuration (`~/.gasp/`), plugin system, and the embedded HTML5 listener web player.
- **gaspd**: Background daemon (`Gasp.Daemon`) that runs the broadcast engine, HTTP stream server, and audio pipelines headlessly.
- **gasp**: Desktop console (`Gasp.App`) powered by Photino.Blazor (WebKitGTK) and MudBlazor, providing a 1:1 studio console UI.

## 2. Linux Audio Pipeline (PipeWire & PulseAudio)
`gasp` targets both **PipeWire** (via `pipewire-pulse`) and **PulseAudio** using standard `pulseaudio-utils` (`pactl`, `parec`, `pacat`):
- **Virtual Audio Cable**: `module-null-sink` creates `gasp_sink` (and `gasp_sink.monitor`) and `gasp_mic` without kernel drivers.
- **App Routing & Capture**: `pactl list sink-inputs` enumerates audio-producing applications across both Wayland and X11; `pactl move-sink-input` routes them into `gasp_sink`, captured via `parec`.
- **Microphone & Monitoring**: `parec` captures mic input; `pacat` provides low-latency headphone monitoring and virtual mic output.
- **MPRIS2 Metadata**: Queries `org.mpris.MediaPlayer2.*` over D-Bus (`dbus-send` / `playerctl`) for now-playing metadata, artwork, and transport controls.

## 3. Data Directory (`~/.gasp/`)
All profiles, SQLite music library (`library.db`), themes, voice effects, playlists, plugins, and crash logs are stored in `~/.gasp/`.
