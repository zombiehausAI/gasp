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

## Done

Listener server (stream, web player, read-only status routes, live events), up to 16 stations with
their own mounts, PipeWire capture of the system mix, one application or a device, MP3 and AAC
encoding with restart on stall, a music library (folders, tags, indexed search) shared with 1.x, a built-in
player per station with queue, crossfade, shuffle and repeat, saved playlists (the same files as 1.x), local monitoring (needs `pacat`), the microphone (push to talk or mute, ducking, gain, low cut, hear
myself) mixed into the selected station, per-station volume, the DJ mixer
EQ and broadcast processor, single-instance lock, the profile's basic settings, a control API
(`docs/control-api.md`) with API keys, and a first console window: on-air button, station bar and
station settings, player and library cards, cards that can be dragged, collapsed, added and removed, meters, branding and
bitrate. Other cards are placeholders.

## Not done

Full profiles, TLS for remote control, Icecast ingest, Opus and FLAC, importing a playlist from elsewhere, fade in/out, audition, tag editing, cover art,
other applications' metadata, chat, reactions, history, requests, effects, plugins, most console
screens. See `docs/qt-rewrite-contract.md` and `docs/ui-inventory/`.

Application capture follows one audio stream; an application with several (such as a browser) is
not mixed yet.
