# gasp 2.0 (Qt/C++), in development

Needs CMake, a C++20 compiler, Qt 6.8+ (Core, Network, Test; for the console also Quick and
QuickControls2), libpipewire-0.3, SQLite (with FTS5), TagLib 2 and ffmpeg.

```bash
cmake -S qt -B qt/build && cmake --build qt/build -j
ctest --test-dir qt/build --output-on-failure     # no audio server needed
qt/build/gaspd --data-dir /tmp/gasp2 --port 19696
```

Then, in another terminal, `qt/build/gasp` opens the console for the local daemon. For a remote one:
`GASP_API_KEY=… qt/build/gasp --url http://host:9697`.

The daemon starts all stations when it launches. Each station's audio source (system mix, one
application or a device) is chosen in its settings; `--tone` broadcasts a test tone instead. Use a separate `--data-dir` to run
beside 1.x, which holds the lock on `~/.gasp`.

## Status

What works and what is missing is listed in the [main README](../README.md). Keep that list current.
