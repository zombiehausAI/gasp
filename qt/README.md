# gasp 2.0 (Qt/C++), in development

Needs CMake, a C++20 compiler, Qt 6.5+ (Core, Network, Test), libpipewire-0.3 and ffmpeg.

```bash
cmake -S qt -B qt/build && cmake --build qt/build -j
ctest --test-dir qt/build --output-on-failure     # no audio server needed
qt/build/gaspd --data-dir /tmp/gasp2 --port 19696 # captures the default output
```

`--tone` broadcasts a test tone; `--sink NAME` captures one sink. Use a separate `--data-dir` to run
beside 1.x, which holds the lock on `~/.gasp`.

## Done

PipeWire capture, MP3 encoding with restart on stall, listener server (stream, web player, read-only
status routes, live events), single-instance lock, the profile's basic settings, and a control API
(`docs/control-api.md`) with API keys.

## Not done

Full profiles, TLS for remote control, stations, other formats, metadata, chat, reactions, history, requests, library, player, mixer,
effects, ingest, plugins, Qt UI. See `docs/qt-rewrite-contract.md` and
`docs/ui-inventory/`.
