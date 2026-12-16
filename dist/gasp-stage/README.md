# gasp — Linux Broadcast Console & Streaming Station

**gasp** is the native Linux port of Castium, built on **.NET 10**, **Photino.Blazor + MudBlazor**, and **PipeWire / PulseAudio** (`pactl`, `parec`, `pacat`) with **FFmpeg** live transcoding.

## Architecture
- `gasp` (`src/Gasp.App`): Photino.Blazor + MudBlazor desktop studio console.
- `gaspd` (`src/Gasp.Daemon`): Headless background broadcast daemon for 24/7 stations and systemd user service operation.
- `Gasp.Core` (`src/Gasp.Core`): Cross-platform audio DSP, PipeWire/PulseAudio routing & capture, MPRIS2 D-Bus metadata, FFmpeg encoders, HTTP streaming server, multi-station pipeline, SQLite music library, plugin host, and embedded HTML5 web player.

## Quick Start
```bash
# Manage build, test, run, and packaging
./gasp.sh build
./gasp.sh test
./gasp.sh run
```

See [docs/architecture.md](docs/architecture.md) for the full design, Linux audio routing details, and packaging guide.

## License
MIT — see [LICENSE](LICENSE).
