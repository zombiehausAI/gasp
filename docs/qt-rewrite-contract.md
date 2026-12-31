# Qt/C++ rewrite: compatibility contract

What the rewrite must keep so that listeners, existing user data and existing installs keep working.
Taken from the C# code at `fa59b10` (release 1.1.1) by reading it. Unless marked "tested", behaviour
described here has not been run. When in doubt, the C# source is the reference.

## Decisions

- `gaspd` (C++, Qt Core/Network/Sql, native PipeWire, FFmpeg) has all server functionality: audio,
  library, streaming, stations, chat, requests, scheduling, AI DJ, relay, plugins, profiles, updates.
- The Qt UI only manages the daemon, local or remote, over one control API. It holds no engine state, and
  closing it never stops a broadcast. File browsing shows the daemon machine's files; audio devices are
  the daemon machine's.
- The Qt UI has parity with the current UI: same layout, look and functions, including cards that can be
  dragged and rearranged. The inventory in `docs/ui-inventory/` is the checklist.
- 1.1.1 is left as it is. The bugs in section 7 are fixed in the rewrite only.
- The web player (`src/Gasp.Core/Web/Assets`) is served unchanged.
- Plugins are Python only. C# plugins in `plugins/` are ported or dropped.

## 1. Public HTTP server

Source: `Server/HttpStreamServer.cs`. Default port 9696 (`Port` in the profile). If it is taken, the next
free one is used and saved to the profile. Listens on IPv4 and IPv6.

General rules: responses carry `Access-Control-Allow-Origin: *`; `OPTIONS` returns 200 with methods
`GET, POST, OPTIONS` and headers `Content-Type, Accept, Authorization`.

**Station selection**, in order: `?station=` or `?mount=` (mount or id); `/api/{station}/...`;
`/{station}/...`; otherwise the active station.

**Stream URLs:** `/{mount}`, `/{mount}.mp3|.aac|.ogg|.flac` (`.aac`, `.ogg`, `.flac` only for configured
stations), `/stream`, `/stream.mp3`, `/live`, `/listen`. `/` also streams when the User-Agent is a media
player (VLC, LibVLC, foobar2000, Winamp, Lavf, mpv, Audacious, iTunes, QuickTime, Wget, curl).
Response is chunked, with `icy-name`, `icy-genre`, `icy-br`, optional `X-Gasp-Host` and `X-Gasp-Avatar`,
and no-cache headers. Content type: `audio/mpeg`, `audio/aac`, `audio/ogg; codecs=opus` or `audio/flac`.
Offline: 503 `{"error":"Station is offline","isLive":false}`. New listeners get a pre-roll buffer
(`PreRollBuffer.cs`).

**Routes.** "Per station" means `/api/{station}/<name>` works too.

| Method and path | Per station | Purpose |
|---|---|---|
| GET `/listen.m3u` `/playlist.m3u` `/stream.m3u` `/{mount}.m3u`, same for `.pls` | no | Playlist files |
| GET `/api/stations` (`?all=true`) | no | Station list |
| GET `/api/status` | yes | Live state, listeners, format, bitrate |
| GET `/api/metadata` | yes | Now playing |
| GET `/api/albumart` | yes | Image bytes, redirect, or 404 |
| GET `/api/branding`, `/api/banner`, `/api/logo` | yes | Page branding and images |
| GET `/api/events` | yes | Server-sent events (below) |
| GET `/api/network` | no | Local and public URLs, UPnP state |
| GET, POST `/api/chat` | yes | POST body `{text, sender, clientId}` |
| GET, POST `/api/reactions` | yes | POST body `{type, clientId}` |
| POST `/api/reactions/clear` | yes | Optional `songKey` |
| GET `/api/history` (`?limit=`), POST `/api/history/clear` | yes | Song history |
| POST `/api/requests` | yes | `{query, dedication}` |
| GET `/api/poll/current`, POST `/api/poll/vote` | no | Vote body `{pollId, optionIndex}` |
| POST `/api/party/celebrate` | no | `{sender}` |
| GET `/greenroom` | no | HTML page built into the server, not in `Web/Assets` |
| GET, POST `/api/greenroom/chat`, POST `/api/greenroom/auth` | no | Passcode in `X-GreenRoom-Passcode`, `?pin=`, or body |
| GET `/manifest.webmanifest` `/manifest.json` `/assets/manifest.webmanifest` | yes | Generated per station |
| GET `/admin/metadata?mode=updinfo&mount=&song=` | no | Icecast metadata update |

Any other path serves a web player asset (`/assets/` prefix optional, `/` is `index.html`). In
`index.html`, the contents of `#webTitle` and `#stationBrand` are replaced with the station's page title
and name. `sw.js` needs `Service-Worker-Allowed: /`.

The exact JSON field names are defined by the builders in `HttpStreamServer.cs` and consumed by
`player.js`. Capture real responses from the C# server and use them as test fixtures.

**Server-sent events.** Each message is `data: {json}` with a `type`.

- On connect: `reaction_init`, `history_init`, `chat_init`, `stats`, `metadata`, `queue`, `branding`,
  `stations_update`, and `poll_update` if a poll is running.
- Every 2 s: `metadata`, `stats`, `queue`, `branding`, `stations_update`.
- On change: `chat`, `chat_message_deleted`, `chat_clear`, `chat_status`, `assign_nickname`,
  `chat_user_banned`, `chat_user_unbanned`, `reaction`, `reaction_reset`, `history_update`,
  `poll_update`, `poll_ended`, `party_celebrate`, `greenroom_chat`.

**Source ingest** (stations with `SourceType` IcecastIngest): Icecast `SOURCE /{mount}` or HTTP `PUT`.
Password from `ice-password` or Basic auth (password part), checked against the station's
`IngestPassword`; `ice-name` is the DJ name. Replies `HTTP/1.0 200 OK`, 401, or 404.

## 2. Data directory `~/.gasp`

| Path | Content |
|---|---|
| `active_profile.txt`, `<name>.json` | Profiles. `GaspProfile` in `Configuration/GaspProfile.cs`: PascalCase keys, enums as numbers. Station list is inside. |
| `library.db` | Track index (below) |
| `playlists/` | `.m3u`, `.m3u8`, `.json` |
| `song_reactions.json` | Reaction counts, keyed `"artist - title"` in lower case |
| `assets/`, `themes/`, `voice_effects/`, `voices/`, `models/`, `engines/`, `ai_dj/` | User media, themes, effects, TTS models and environments |
| `plugins/`, `plugins_state.json` | Plugins; state is a JSON array of disabled ids |
| `admin.json` | `Enabled`, `Bind` (default 127.0.0.1), `Port` (9697), `CertPath` (PFX), `CertPassword` |
| `api_keys.json` | `Id`, `Name`, `Hash` (hex SHA-256), `CreatedUtc`, `LastUsedUtc`. Keys are `gasp_` + base64url of 32 bytes |
| `connections.json` | Remote daemons: `Id`, `Name`, `Url`, `Key`, `IsLocal`, `TrustedCertSha256` |
| `gasp.lock` | One engine per user |
| `update-state.json`, `updates/` | Updater |

Secret files are written through a temporary file with mode 0600.

`gasp.lock`: .NET takes it with `FileShare.None`, which should be an `flock` on Linux. Use `flock`, not
`QLockFile`, and check that old and new engines exclude each other.

Keep unknown JSON keys when rewriting a file, so switching back to the C# release does not lose settings.

```sql
CREATE TABLE tracks (
  id TEXT PRIMARY KEY, file_path TEXT NOT NULL UNIQUE, directory_path TEXT NOT NULL,
  file_name TEXT NOT NULL, title TEXT NOT NULL, artist TEXT NOT NULL, album TEXT,
  duration_ms INTEGER NOT NULL, format TEXT NOT NULL, file_size INTEGER NOT NULL,
  last_modified_ticks INTEGER NOT NULL, indexed_at_utc TEXT NOT NULL);
```

Indexes on `file_path`, `directory_path`, `artist`, `title`, `format`. WAL mode.
`last_modified_ticks` is .NET ticks (100 ns since 0001-01-01 UTC); convert, or every file is re-scanned.
Indexed extensions: mp3, wav, m4a, aac, flac, wma, aiff, ogg.

## 3. Remote management

Replaced by the new control API, which is not designed yet. Keep:

- API keys as above, sent as `X-Gasp-Key` or `Authorization: Bearer`; no localhost exemption over TCP.
  A local UI uses a Unix socket limited to the same user (`docs/control-api.md`).
- Off by default, loopback by default, TLS with optional certificate pinning on the client.
- GET `/_gasp/health` (no auth) and `/_gasp/whoami` (`{gasp, key, version}`), so consoles can test a
  connection.
- CLI: `gaspd key add|list|revoke`, `gaspd admin status|enable|disable|tls`, `gaspd --version`;
  `gasp connect <name>`.

A 1.x console cannot manage a 2.x daemon (it opens the daemon's web UI), so both ends must upgrade.

## 4. Python plugins

Source: `Plugins/gasp.py`, `Plugins/PythonPlugin.cs`, `Plugins/PluginLoader.cs`.

Found in `~/.gasp/plugins` and `Plugins/` next to the binary: a folder (optional `plugin.json` with
`Id, Name, Version, Author, Entry, Description`; entry defaults to `main.py`, then `plugin.py`, then the
first `.py`) or a single `.py`. One process each, one JSON object per line.

- Host to plugin: `{"type":"init","station":{"station_name","port"}}`,
  `{"type":"event","event":...,"data":...}`, `{"type":"shutdown"}` (killed after 1 s).
- Events: `metadata_changed` (`title, artist, album, duration`), `broadcasting_state_changed` (`is_live`).
- Plugin to host: `status`, `log`, `update_metadata`.

**Python plugins do not work on Linux today** (from the code): the loader only looks for `python.exe`,
`python3.exe` and `py.exe`, and venvs under `Scripts/`; `PYTHONPATH` is joined with `;`; `gasp.py` is not
copied into the build output. Also, `listener_count_changed` and `song_requested` are never sent, and
`update_metadata` is ignored.

The rewrite should implement what `gasp.py` describes: find `python3` and `bin/` venvs, ship `gasp.py`,
send all four events, honour `update_metadata`.

## 5. Audio

- Internal format: s16le, 44100 Hz, stereo.
- Virtual devices: null sinks named `gasp_sink` and `gasp_mic`. Never create a second sink with the same
  name. Apps are moved into them; their `.monitor` is captured.
- Today: `parec` at 20 ms latency, `pacat` at 40 ms, FFmpeg processes for encoding (`libmp3lame`, `aac`
  in ADTS, `libopus` in Ogg, `flac`).
- Keep: an encoder is restarted if PCM flows but nothing comes out for 6 s; queues are bounded and drop
  the oldest data; child process stderr is always drained.

## 6. Packaging and upgrade

- Release assets `gasp-vX.Y.Z-linux-x64.tar.gz` and `.sha256` on `zombiehausAI/gasp`.
- The tarball has one top folder containing `gasp`, `gaspd`, `install.sh`, `gasp.desktop`,
  `gaspd.service`, `gasp.svg`, `gasp.png`, `VERSION`.
- The installed updater runs `tar -xzf --strip-components=1`, then `bash install.sh install` with
  `GASP_UPDATE=1`. A daemon update also sets `GASP_NO_DAEMON_RESTART=1`.
- Installs are user-level under `~/.local`. The C# build is self-contained. The new build needs a plan for
  Qt: bundle it, or depend on the distribution's packages (and have `install.sh` check for them).
- `push` to `main` with a new `VERSION` publishes a release that existing installs will offer to install.

## 7. Bugs in 1.1.1 that the rewrite must not copy

Security (from reading the code, not exploited):

1. **"Restrict to local network" has no effect.** The public port forwards to an internal listener over
   loopback without adding `X-Forwarded-For`, so every client looks local. A client can also send that
   header itself.
2. **The internal listener (public port + 1000 or later) accepts connections on all interfaces.**
3. **Green room messages are sent to every `/api/events` listener**, without the passcode.
4. **`/api/reactions/clear` and `/api/history/clear` need no authentication.**
5. Green room posts set their own `isHost` flag. Default passcodes (`party4242`, ingest `castpass`) are
   the same on every install, and an empty ingest password allows anyone.
6. Chat identity uses the client-supplied `X-Forwarded-For`, so bans can be evaded.

Functional:

1. **Recursive folder browsing misses subfolders**: the query appends `\%` (a Windows separator). Tested
   against SQLite with the same pattern.
2. **Removing a library folder also removes its namesakes**: removing `Music` deletes `Music2`. Tested
   the same way. `%` and `_` in paths are not escaped either.
3. The green room page subscribes to `/events`, which is not the event route; it relies on polling.
4. Search is `LIKE '%term%'` over four columns (full scan). Use FTS5 with the trigram tokenizer.
5. The CLOUD/LOCAL library filter matches only Windows paths.
6. Python plugins (section 4).

## Not covered yet

Needed before building the matching part:

- Control API between UI and daemon.
- (Done) The UI feature inventory is in `docs/ui-inventory/`. It lists features that are stubbed or
  broken in 1.1.1; whether the rewrite builds or drops each is undecided.
- DSP behaviour: mixer, ducking, EQ, sound processor, voice effects, crossfade, silence and dead air.
- Relay, AI DJ and TTS engines, scheduler, rotation, song requests.
- MPRIS metadata, UPnP, updater UI, tray.
- File formats for playlists, themes, voice effects, voice profiles and AI settings.
