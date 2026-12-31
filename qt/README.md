# gasp 2.0 (Qt/C++), in development

Needs CMake, a C++20 compiler, Qt 6.8+ (Core, Network, Test; for the console also Quick and
QuickControls2), libpipewire-0.3, SQLite (with FTS5), TagLib 2 and ffmpeg.

Use [`../gasp.sh`](../gasp.sh) from the repository root:

```bash
./gasp.sh doctor    # what is missing
./gasp.sh test      # build and test; no audio server needed
./gasp.sh dev       # daemon and console, data in ~/.gasp-dev, port 19696
./gasp.sh daemon    # or each on its own, in two terminals
./gasp.sh run
./gasp.sh package   # release archive in dist/
```

For a remote daemon: `GASP_API_KEY=… qt/build/gasp --url http://host:9697`.

The daemon starts all stations when it launches, unless `--off-air` is given. Each station's audio
source (system mix, one application or a device) is chosen in its settings; `--tone` broadcasts a
test tone instead. Unix socket paths must stay under about 100 characters.

## Status

What works and what is missing is listed in the [main README](../README.md). Keep that list current.
