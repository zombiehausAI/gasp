# gaspd control API (draft)

Separate from the public listener port. HTTP with JSON bodies; errors are `{"error": "..."}`.

## Transports

- **Unix socket** `$XDG_RUNTIME_DIR/gasp/control.sock`, directory mode 0700. Only the same user can
  open it, so no key is needed. A local UI uses this.
- **TCP**, off until `gaspd admin enable` (default 127.0.0.1:9697). Every request needs
  `X-Gasp-Key` or `Authorization: Bearer`, from localhost too. `gaspd admin tls` makes a
  self-signed certificate (or takes `--cert`/`--key`, or a PKCS#12 `--cert` with `--password`, as
  1.x's `admin.json` holds it). A configured certificate that cannot be loaded keeps TCP off.
  Clients pin a self-signed certificate by its SHA-256 fingerprint.

## Implemented

| Method and path | Body | Result |
|---|---|---|
| GET `/_gasp/health` | | No key needed |
| GET `/_gasp/whoami` | | `{gasp, version}` |
| GET `/v1/state` | | `{live, listeners, port, profile, activeStationId, stations}` (stations below), plus `formats`: `{id, name, min, max}` for each `AudioFormat` this FFmpeg can encode (`min`, `max` kbit/s; both 0 where there is no bitrate) |
| POST `/v1/broadcast/start`, `/stop` | | Starts or stops the active station; returns state |
| POST `/v1/stations` | | Adds a station (up to 256) |
| PATCH `/v1/stations/{id}` | Any subset of the station's profile fields, e.g. `MountPoint`, `SourceType`, `TargetProcessName`, `CaptureDeviceId`, `AudioFormat`, `Bitrate` | Changes its settings |
| DELETE `/v1/stations/{id}` | | Removes it; the primary station stays |
| POST `/v1/stations/{id}/start`, `/stop`, `/select` | | Starts, stops or makes it the active station |
| GET `/v1/audio/targets` | | `{sinks, sources, apps}`, refreshed every 2 s |
| GET `/v1/library` | query: `search`, `folder`, `sort` (`title`, `artist`, `duration`), `offset`, `limit` (≤500) | `{total, tracks}` |
| GET `/v1/library/status` | | `{folders, tracks, scanning, scanned, found}` |
| POST, DELETE `/v1/library/folders` | `{path}` | Adds and scans a folder, or removes it and its tracks |
| POST `/v1/library/scan`, `/scan/cancel` | | Rescans all folders, or stops |
| GET `/v1/fs` | query: `path` | `{path, parent, folders, files}` on the daemon's machine; `files=audio` also lists audio files |
| GET `/v1/stations/{id}/queue` | query: `offset`, `limit` | `{total, revision, tracks}`; a track's `id` is its queue entry |
| POST `/v1/stations/{id}/queue` | one of `{add: [library ids]}`, `{addAll: {search, folder}}`, `{remove: [entries]}`, `{top: […]}`, `{bottom: […]}`, `{shuffle: true}`, `{clear: true}`, `{edit: {entry, title, artist, album}}` (what it is announced as; the file is not changed) | `{total, revision}` |
| POST `/v1/stations/{id}/player` | `action` (`play` with optional `entry`, `pause`, `stop`, `next`, `previous`, `seek` with `position` in ms), `shuffle`, `repeat` (0 off, 1 all, 2 one), `crossfade` (seconds), `fade` (seconds to fade in on play and out on pause or stop), `monitor` (play on the daemon machine's default output) | state |
| GET, POST `/v1/audition` | `action` (`start` with `track` (library id) or `station` and `entry`; `pause`, `play`, `seek` with `position` in ms, `stop`) | `{active, playing, title, artist, duration, position, onAir}`. A private preview on the daemon machine's default output; `onAir` warns that a station capturing the system mix will broadcast it |
| GET `/v1/art` | query: `track` (library id) or `station` (its current song) | `{data}`: a `data:` URL of the cover, or empty |
| GET, POST `/v1/profiles` | `action` (`switch`, `copy` the current settings, `delete`), `name` | `{active, profiles}`. After a switch the daemon rebuilds its engine, so clients are disconnected briefly |
| GET `/v1/playlists` | | `{playlists}`, file names, newest first |
| POST `/v1/playlists` | `action` (`load`, `merge`, `save`, `rename`, `duplicate`, `delete`), `name`; `station` for the first three; `to` for rename; `overwrite` for save | `{playlists}` |
| GET `/v1/mic` | | `{live, mode, monitor, device, gain, lowCut, effect, effects, problem}` |
| POST `/v1/mic` | `action` (`tap` toggles the latch or mute; `down`, `up` for holding), and/or `mode` (`PushToTalk`, `PushToMute`), `monitor`, `device`, `gain` (dB, ±12), `lowCut`, `effect` | As above. A `down` not repeated within 2 s is released |
| GET, PATCH `/v1/eq` | Profile `DjEq` keys (e.g. `LowGainDb`, `LowKill`, `Bands10Db`, `MasterGainDb`), or `{preset}` | Settings, `presets` and a 48-point `curve` |
| GET, PATCH `/v1/processor` | `enabled`, `preset`, `drive`, `target`, `ceiling`, `width` | Settings |
| GET `/v1/soundboard` | | `{builtin, custom, volume}` |
| POST `/v1/soundboard` | one of `{play: name}`, `{custom: index}`, `{add: {name, path}}`, `{remove: index}`, `{volume}` (0–150) | As above |
| GET, POST `/v1/chat` | `station` (default: active) and one of `{send}`, `{delete: id}`, `{clear: true}`, `{ban: message id}`, `{unban: userId}`, `{block: word}`, `{unblock: word}`, `{assign: message id, name}` | `{station, enabled, messages, blacklist, bans}` |
| GET, POST `/v1/requests` | `station`, `action` (`accept`, `decline`, `up`, `down`, `remove`, `clear`), `id` | `{station, enabled, items}` |
| GET, POST `/v1/history` | `station` and one of `{remove: id}`, `{clear: true}`, `{resetReactions: true}` | `{station, enabled, items, reactions}` |
| GET, POST `/v1/poll` | `station` and `{start: {question, options}}` (2–6 options) or `{end: true}` | `{station, poll}` |
| POST `/v1/nowplaying` | `action` (`playpause`, `next`, `previous`) | Controls the application the active station is showing; state |
| GET `/v1/themes` | | `{themes, directory}`; `state.theme` is the console's current one |
| GET, PUT `/v1/layout` | `{columns, collapsed}` and optionally `names`, `mode` (width preset), `left`, `right` | Card layout, stored in the profile |
| GET `/v1/profile` | | Editable settings, named as in the profile file |
| PATCH `/v1/profile` | Any subset | Applied together or not at all |
| GET `/v1/events` | | Server-sent events: `state`, `targets`, `layout`, `mic`, `soundboard`, `eq`, `processor`, `chat`, `requests`, `history`, `poll` (as the routes above, for the active station), `library`, `playlists` `player` (active station, at most 5 a second) and `audition` on change, `levels` 20 times a second (with `reduction`: processor limiter, low, mid, high in dB) |
| GET, POST `/v1/listeners` | query `station` (default: the active one); POST `{kick: id}` | `{station, count, peak, format, bitrate, listeners: [{id, address, seconds, bytes}]}` |
| GET, POST `/v1/watchdog` | any of `Enabled`, `SilenceSeconds` (3–30), `FallbackSound`, `AutoPlayBackup`, or `{reset: true}` | Settings, `quiet` (seconds), `silent`, `incidents` |
| GET, POST `/v1/schedule` | one of `{enabled}`, `{add: {Name, ActionType, ActionPayload, TriggerType, Minute, Hour, IntervalMinutes}}`, `{remove: id}`, `{toggle: id, on}`, `{fire: id}` | `{enabled, events}`, with `nextSeconds`. `ActionType`: 0 sound, 1 chat message, 2 web theme, 3 poll (`question \| option \| option`). `TriggerType`: 0 hourly, 1 daily, 2 interval. Actions apply to the active station |
| GET, POST `/v1/relays` | one of `{add: {StreamUrl, Name}}` (for the active station, switched off), `{remove: id}`, `{connect: id, on}`, `{set: id, Volume, IsMuted, FadeInSeconds, PassthroughTrackMetadata}`, `{cue: id, on}`, `{handOff: bool}` | `{relays: [... connected, status, cue, title, artist], handOff}` |
| GET, POST `/v1/plugins` | `{enable: id, on}` or `{reload: true}` | `{directory, plugins: [{id, name, version, author, description, enabled, running, log}]}` |
| GET, POST `/v1/network` | any of `upnp`, `restrict`, `port` (restarts the engine), `customUrl`, `https`, `reverseProxy`, or `{refresh: true}` | Settings, `status`, and the `local`, `lan`, `internet` and `stream` addresses |
| GET, POST `/v1/rotation` | one of `{set: settings}`, `{add: {bin, track}}`, `{addPlaying: bin}`, `{import: {bin, playlist}}`, `{remove: {bin, index}}`, `{clear: bin}`, `{generate: true}`; bins are `heavy`, `medium`, `gold`, `jingle` | Rules, `bins`, `report`. Generating queues about an hour on the active station |
| GET, POST `/v1/voicetracks` | `{record: bool}`, `{commit: name}` (queued as the next song) or `{remove: name}`. `/v1/audition` takes `recording` to preview one | `{recording, seconds, recordings}` |
| GET, POST `/v1/virtualsink` | `{action}` (`setup` or `use` creates the sinks and makes `gasp_sink` the active station's source; `default`, `restore`, `remove`) or `{move: index, toGasp}` | `{available, problem, created, isDefault, onStation, apps}` |
| GET `/v1/profiles/export` | query `name` | `{name, data}`: the profile as saved. `POST /v1/profiles` with `{action: "import", name, data}` brings one in under a free name |

Each entry in `stations` has `id`, `name`, `mount`, `primary`, `live`, `listeners`, `problem`
(why a live station is silent or cannot start) and its `SourceType`, `TargetProcessName`,
`CaptureDeviceId`, `AudioFormat`, `Bitrate`, `EnableChat`, `EnableSongRequests` and
`EnableSongHistory` (change them with PATCH on the station). For stations not using the
built-in player, `nowTitle`, `nowArtist` and `nowPlaying` come from MPRIS.

## Listener port

GET routes of 1.x for the player, plus `POST /api/chat`, `/api/requests`, `/api/reactions` and `/api/poll/vote`
(`/api/{station}/…` or `?station=`), and `GET /api/albumart` for the current cover: the built-in player's, or the `mpris:artUrl` of the application being captured, which gaspd fetches and serves itself. Posts need `Content-Type: application/json`, at most 4 KiB.
Over the limit is 429. There are no clear or moderation routes here.

A station whose source is Icecast ingest (`SourceType` 4) also takes `SOURCE /{mount}` and `PUT /{mount}` from one DJ at a time (MP3, AAC, Ogg or FLAC, not chunked), and `GET /admin/metadata?mode=updinfo&mount=/{mount}&song=Artist+-+Title`. Both need the station's `IngestPassword` (HTTP Basic, `ice-password` or `pass`); ten wrong ones in a minute block an address for the rest of it.

## To add

Audio routing, polls, scheduler, AI DJ, relay, themes, assets and remote file browsing, plugins,
profile import and export, updates. The operations each screen needs are listed in `docs/ui-inventory/`.
