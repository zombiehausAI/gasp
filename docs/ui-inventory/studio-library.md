# Studio Library & Playlist Manager: parity checklist

Source: `src/Gasp.UI/UI/Components/StudioLibraryModal.razor` (`:N` = line in that file). Service behaviour
is cited by file name (all in `src/Gasp.Core/Audio`). Taken from reading the code; nothing was run.
`BROKEN` = defect or stub in 1.1.1. Do not copy it without deciding to.

## Opening, window, theme

- [ ] Modal opened from header "📚 Music Library" and player "⛶ Studio Library" (`Dashboard.razor:827`, `:4843`). Host passes mic/mixer and mic callbacks (`Dashboard.razor:837`).
- [ ] Closes only with ✕ (`:118`, `:4014`); closing stops audition. Clicking the backdrop does not close it.
- [ ] State survives close/reopen within a session (the component stays instantiated): view, filters, page, selection, size, art toggle, target duration. Nothing of this is persisted.
- [ ] Size presets (`:101-117`, `:999-1022`): Standard 1180x760 (default), Large 1560x900, both clamped to the window; Full = edge to edge, no radius or border.
- [ ] Light variant when the profile's `WebTheme` is a light theme (`:2857`, CSS `:2654-2792`); otherwise dark.
- [ ] Dark palette (`:983-2652`): body `#12141a`/`#141720`, sidebar `#101217`, deck `#0d0f14`, accent `#00d2ff`, live `#ef4444`, cue `#f59e0b`, ok `#10b981`.

## Layout, top to bottom

1. Header (`:22-120`)
2. Scan banner, only while scanning (`:123-135`)
3. Tools command bar, scrolls horizontally, toast at right (`:138-243`)
4. Split workspace (`:246-714`): sidebar, fixed 320 px, scrolls (`:249-380`, `:1660`); main area (`:383-713`): view toggle, filter strip, batch strip, table, pagination
5. Headphone audition deck (`:717-776`)

No tabs apart from the two view modes. No splitter.

## Header

- [ ] Icon, title, "Broadcast Studio Edition" badge, subtitle; pulsing "ON AIR" pill when the selected station is live (`:24-43`).
- [ ] "Channel:" combo: `Name ★(if primary) (mount)`; switching resets page and selection, and writes `ActiveStationId` to the profile and saves it (`:48-55`, `:3809-3823`).
  - BROKEN: initialised once (`:2984`), so it does not follow later station switches on the dashboard.
- [ ] Show clock pill (`:58-68`): queue total duration (`HHh MMm SSs`, or `MMm SSs` under 1 h, `:4007`), track count, and when a target is set `±HHh MMm` (red if total >= target, else amber; `:2966-2981`). Click opens Target Duration.
- [ ] Mic HUD (`:71-85`): TALK / ON AIR button, red when live, pulsing dot.
  - Click: toggles toggle-mute (PushToMute mode) or latch (other modes) (`Dashboard.razor:2357`).
  - Press/hold: push-to-mute or push-to-talk while held (`Dashboard.razor:2373-2393`). Off air, also starts/stops mic capture.
  - BROKEN (likely, untested): a single click fires down, up and click, so tap and hold are not told apart.
- [ ] 🎧 sidetone toggle, green when on; saved as profile `MicMonitoring` (`Dashboard.razor:2395`).
- [ ] The mic controls act on the dashboard's active mixer, not the modal's Channel (`:2805`).
- [ ] "+ Add Files": multi-select open dialog (filters: all audio, MP3, FLAC, WAV, M4A/AAC, all files) appends to queue; toast (`:3899-3913`).
- [ ] "📁 Add Folder": see Folders (`:91`).
- [ ] "📂 Import": open `.m3u/.m3u8/.json`, starting in the playlists dir; replaces the queue (`:3915-3929`).
- [ ] "💾 Save": save dialog, default `StationMix_yyyyMMdd_HHmm.m3u8`, types m3u8/m3u/json; saves the queue only (tooltip says "library") (`:3931-3947`).

## Scan banner

- [ ] "Indexing Audio Tracks:", current file, `(scanned / total)`, "Cancel Indexing" (`:123-135`).
- [ ] The dashboard header also shows a scan pill with cancel (`Dashboard.razor:820-824`).
- [ ] On finish: tree and count refresh, library view reloads, toast "Indexed N tracks (C cached, M new) in Xs" or "cancelled" (`:3164-3173`).

## Tools command bar (all act on the selected station's queue)

Groups: Hygiene, Smart Rotation, Show Timing, Display, Transitions.

- [ ] Deduplicate: drop later tracks with the same path OR same `artist - title`, case-insensitive; toast with count or "clean" (`:3240-3266`).
- [ ] Prune Missing: remove tracks whose file does not exist; toast (`:3269-3296`).
- [ ] Reshuffle Order: permanent shuffle (`:3299-3315`).
- [ ] Artist Separation: greedy by largest artist group, avoiding the last min(4, groups-1) artists, with fallback (`:3318-3368`). No-op for <= 2 tracks.
- [ ] Insert Jingles: opens dialog.
- [ ] Target Duration: opens dialog.
- [ ] Hide Art / Show Art, default shown (`:205-212`).
- [ ] X-Fade toggle, label `⚡ X-Fade 3.5s` / `X-Fade OFF` (`:219-229`).
- [ ] "⚙️ Settings": crossfade dialog (`:230-234`).
- [ ] Toast: one line, auto-clears after 5 s, ✕ dismisses (`:237-242`, `:3023-3028`).
- BROKEN: Deduplicate, Prune, Reshuffle, Separation, Jingles and Move Top/Bottom go through `LoadTracksToActive`, which sets the current index to 0 without stopping playback (`LocalMusicPlayerService.cs:262-274`). While on air, the ON AIR mark and "next" point at the wrong track.

## Sidebar

### My Music Folders (`:252-326`)

- [ ] Title with count; "Subfolders" checkbox (default on, not persisted; controls scan recursion); "+ Add".
- [ ] Empty state with "+ Add Music Folder" (text mentions Windows drives `C:`, `D:`).
- [ ] Card: icon (☁️ for Google Drive/pCloud/OneDrive/Dropbox/`G:\`/`P:\`, else 📁; `:3973`), folder name, full path (elided, tooltip). Highlighted when it is the library filter. List max height 240 px.
- [ ] Click card: switch to Library DB filtered to this folder, page 1 (`:3185`). Selection is not cleared.
- [ ] ▶ Scan: background index (`:3150`). BROKEN: silently ignored if a scan is already running (also after Add/Edit).
- [ ] 📁 expand/collapse subfolder tree; "No subdirectories detected" when empty (`:310-321`). Rows: name + recursive track count, click filters, active highlight, all descendants shown expanded (`:3215-3233`). Tree comes from indexed tracks, not the filesystem.
- [ ] ✏️ change path: folder dialog starting at old folder, replaces the entry, scans the new one (`:3081-3101`). BROKEN: old folder's tracks stay in the DB.
- [ ] 🗑️ remove (no confirm): drop from list, remove its tracks from the queue and DB, toast (`:3103-3121`).
  - BROKEN: path-prefix match also removes namesakes (`Music` takes `Music2`), here and in `LibraryDatabaseService.cs:310-312`.
  - BROKEN: tree/count refresh races the delete; library table and folder filter are not refreshed.
- [ ] Add: folder dialog; duplicates (case-insensitive) not re-added; always scans (`:3063-3079`).
- BROKEN: rescans never delete DB rows for files that are gone (`LibraryIndexService.cs:67-255`).

### Saved Playlists (`:329-361`)

- [ ] Count, subtitle `~/.gasp/playlists`, empty text. `.m3u/.m3u8/.json`, newest first, names with extension, max height 180 px (`:3137-3148`).
- [ ] Load: replaces queue and stops playback, no confirm (`:3949`). BROKEN: toast says loaded even if no file in it exists (queue unchanged; `LocalMusicPlayerService.cs:1136`).
- [ ] Merge: append (starts playing if queue was empty and idle) (`:3443-3459`).
- [ ] 📋 Duplicate: `name (Copy).ext`; BROKEN: silently overwrites an existing copy (`:3461-3478`).
- [ ] ✏️ Rename: dialog, extension kept. BROKEN: silent no-op if the target exists; name not validated (path separators accepted) (`:3485-3504`).
- [ ] 🗑️ Delete, no confirm (`:3506`).
- BROKEN: list is read only when empty on open, or after save/clone/rename (`:3014`), so playlists saved elsewhere do not appear.

### Switch Channel Station (`:364-378`)

- [ ] One chip per station: live dot (red), name, `N trks`, active highlight. Same action as the Channel combo.

## View mode bar (`:386-417`)

- [ ] "🎶 Active Queue" (badge: queue count), default. "📁 Library DB" (badge: total indexed, `N0`). Switching resets page and selection (`:3582`).
- [ ] Library only, with folder filter: path tag, "Subfolders" (include nested, default on), "+ Enqueue Folder", ✕ clear filter. Without: hint text.
- [ ] Enqueue Folder: all tracks ordered artist, title; toast. If none found, starts a scan instead (`:3200-3213`).
  - BROKEN: recursive match appends `\%` (`LibraryDatabaseService.cs:346`, `:428`), so subfolders are never included, in both browse and enqueue.

## Search, filter, sort (`:420-471`)

- [ ] Search box, placeholder "Search by title, artist, or album...", live per keystroke, ✕ clears. Also matches file name. Case-insensitive substring.
  - Library view: no debounce or cancellation (stale results can win); `%`/`_` not escaped.
- [ ] Format: All, MP3, FLAC, WAV, M4A/AAC, OGG. BROKEN in library view: M4A excludes `.aac` (`LibraryDatabaseService.cs:358`); queue view includes it (`:3707`). No option for WMA/AIFF, which are indexed.
- [ ] Source: All, Local, Cloud ("G:, P:, etc."). BROKEN: library SQL matches Windows paths only (`LibraryDatabaseService.cs:363-369`); queue view uses path substrings (`:3981`).
- [ ] Sort: Track Title (default), Artist, Duration, File Format; ↑/↓ button. No header-click sorting.
- [ ] Any change returns to page 1.
- BROKEN: the queue view is always sorted (by title by default) with no "queue order" option (`:3717-3722`). `#` is the row number, not the queue position, and Move/Reshuffle/Separation/Jingles have no visible effect. Recommend adding "Queue order" as the default.

## Batch strip (`:474-512`)

- [ ] "**n** of N selected" (N = filtered total).
- [ ] With a selection: "▶ Play Selected" (first selected: playlist order in queue view, current page only in library view; `:3801`).
- [ ] Queue view with selection: ⬆ Move to Top, ⬇ Move to Bottom (keep relative order), 🗑 Remove Selected (`:3541-3565`, `:3771`).
- [ ] Library view with selection: "+ Enqueue Selected", then clears selection (`:3757`). BROKEN: only selected rows on the current page are enqueued.
- [ ] Right: "Select Page" (adds page), "Invert", "Deselect"; queue view also red "Clear All Tracks" (no confirm; stops playback and audition; `:3785`).
- BROKEN: Invert inverts the current page and discards selections on other pages (`:3567`).

## Multi-select

- [ ] Checkboxes only; row click does nothing; no Shift/Ctrl ranges. Selection is by track id and persists across pages, filters and sorting.
- [ ] Header checkbox: check = select page, uncheck = deselect all. BROKEN: its checked state compares selection count with page size, not membership (`:545`).

## Track table (`:515-685`)

- [ ] States: "Querying Database..."; "No Audio Tracks Found" with one of three messages (filters active / empty folder / empty queue) plus "+ Add Audio Files" and "📁 Configure Music Folder" buttons (`:522-539`).
- [ ] Sticky header. Columns (`:544-554`): checkbox 44, # 50 (continues across pages), Status 90, Title & Artist (stretch), Album 130, Type 80, Duration 90 (right), Actions 140 (right).
- [ ] Status, in priority order: ON AIR (pulsing), 🎧 CUE, ⚠️ MISSING, READY. Row tint for on-air, cue, selected; hover.
  - BROKEN: MISSING is set only by Prune, which also removes those tracks (`:3287`), so it is practically never visible.
- [ ] Title cell: optional 34 px art or 🎵 placeholder, title, "☁️ Cloud" chip (tooltip path), artist below; tooltips.
  - BROKEN: library rows never have art (`LibraryTrackRecord.ToPlaylistTrack` sets none, `LibraryDatabaseService.cs:26-35`).
- [ ] Album or "—". Type pill = upper-case extension; FLAC green, WAV cyan, MP3 amber, others grey (`:3991-4005`).
- [ ] Duration `mm:ss`. BROKEN for >= 1 h (hours dropped, `:637`).
- [ ] Row actions: 🎧 cue toggle (amber when active); ▶ play on air (adds to queue if absent by id or path, crossfades if playing; `:3792`); ✏️ edit tags; library: + enqueue (toast) / queue: ✕ remove (removing the current track stops playback).

## Pagination (`:688-711`)

- [ ] Shown only when pages > 1 (so the page-size combo disappears with it).
- [ ] "Showing a–b of N tracks"; Per Page 50 (default), 100, 250, 500, 1,000; « First, ‹ Prev, "Page x of y", Next ›, Last ».
- BROKEN: page is not clamped after removals, which can leave an empty page.

## Audition deck (`:717-776`, `:3829-3893`)

- [ ] Left: 42 px art or 🎧 (pulses while playing), title, artist, "Private Cue Output" badge; idle text "No Track in Cue" + hint.
- [ ] ⏪ 5 s, ▶/⏸ (round amber), ⏹, ⏩ 5 s; disabled with no cue track.
- [ ] Seek slider with `mm:ss` position and duration; live seek while dragging; position polled every 250 ms (`:2991`).
- [ ] Volume 0-100 % step 5, default 80 %.
- [ ] "Send to On-Air ▶" when a track is cued (same as row ▶).
- Output is `pacat` to the default sink of the engine machine (`AuditionPlayer.cs:95-117`). Volume change and seek restart the ffmpeg/pacat pipeline.
- BROKEN: the cued track is looked up only in the queue and current DB page (`:2948`); paging or filtering blanks the deck and disables transport while audio keeps playing.
- BROKEN: cue of a missing file or failed start does nothing visible (console log only).

## Dialogs

Each: title, ✕, backdrop click cancels. No Enter/Esc handling.

- [ ] Edit Track Metadata (`:779-809`, `:3521-3538`): Title, Artist, Album, read-only path, Cancel / Save Changes.
  - BROKEN (stub): Save changes the in-memory object only. Not written to the file or DB; library edits are lost on reload; queue edits survive only if the playlist is saved (JSON/M3U).
- [ ] Jingle & Sweeper Inserter (`:812-845`, `:3371-3422`): read-only path + Browse (mp3, wav, m4a, flac, ogg), "Every N songs" (1-20, default 4), Insert disabled without a file. Inserts `[Station ID] title` after every Nth track; toast. Invalid file or empty queue: silent no-op.
- [ ] Crossfade & Transition Curves (`:848-914`): Crossfade ENABLED/DISABLED, duration 1-10 s step 0.5 (default 3.5); Fade In/Out ENABLED/DISABLED, each 0.5-5 s step 0.5 (default 1.5); sliders disabled when off; applies live; Done. Per station player; no curve choice despite the title. This dialog does not persist the values.
- [ ] Planned Show Target Duration (`:917-946`, `:3425-3440`): minutes 5-720 step 5 (default 60), chips 30m / 1 / 1.5 / 2 / 3 h, Clear Target / Set Target (minimum 5); toasts. Not persisted, not per station.
- [ ] Rename Saved Playlist (`:949-968`).

## Context menus, drag/drop, keyboard

None in this file: no context menu, no drag and drop (no row reordering, no file drop), no keyboard shortcuts, no double-click. Parity needs only the native text-field and table behaviour.

## Engine logic in the UI that must move to the daemon

- [ ] Music folder list: load/save `~/.gasp/music_folders.json` (JSON string array), de-duplication (`:3030-3101`).
- [ ] Folder removal cascade: list, queue, DB (`:3103-3121`).
- [ ] Scan start policy, recursion option (`:3150`).
- [ ] Enqueue folder, with scan fallback (`:3200`).
- [ ] Dedupe, prune, shuffle, artist separation, jingle insertion (`:3240-3422`).
- [ ] Saved playlist list/load/merge/clone/rename/delete/save (`:3137-3148`, `:3443-3518`, `:3949`), with name validation in the daemon.
- [ ] Move to top/bottom, bulk remove, clear (`:3541-3565`, `:3771-3790`).
- [ ] "Play now" (find by id/path, enqueue if absent, play) (`:3792-3807`).
- [ ] Queue search/filter/sort/paging, total duration (`:2956-2964`, `:3691-3737`).
- [ ] Metadata edit (needs a real persisted implementation).
- [ ] Audition player and its state (`:2921-2928`, `:3829-3893`).
- [ ] Mic/mixer state machine (`:2809-2851`, `Dashboard.razor:2357-2408`), including release of push-to-talk if the client disconnects.
- [ ] Active station selection persisted to profile (`:3809`).
- [ ] Cloud/local path classification (`:3981`).
- [ ] Target duration: UI-only today; keep in the UI unless it should be shared between consoles.

## Control API

### Operations

- [ ] Stations: list (id, name, mount, primary, live, queue count); set active.
- [ ] Queue (per station): page(offset, limit, search, format, source, sort, dir) returning rows, filtered total, total count, total duration, current id; add files; add tracks by id; remove ids; move ids top/bottom; clear; play id/path now; dedupe; prune missing; shuffle; separate artists; insert jingle(path, every). Each returns counts for the toast.
- [ ] Playback settings (per station): get/set crossfade on, duration, fade on, fade in, fade out.
- [ ] Library: query(folder, recursive, search, format, source, sort, dir, page, size); total count; folder tree; enqueue folder; update metadata(id); artwork(id).
- [ ] Selection actions should accept ids from any page (or "all matching query"), not just the visible rows.
- [ ] Folders: list, add, change path, remove.
- [ ] Scan: start(path, recursive), cancel, status.
- [ ] Playlists: list, load, merge, clone, rename, delete, save(name, format), import(path).
- [ ] Filesystem browse on the daemon machine: list dir with type filters; used for folder pick, multi-file open, single-file open, save-as.
- [ ] Audition: start(id/path), pause, resume, stop, seek, set volume, get state.
- [ ] Mic: toggle, down, up, sidetone, get state.
- [ ] Theme/profile: whether the current theme is light.

### Events

- [ ] `queue.changed` (station, revision, count, total duration)
- [ ] `player.track` / `player.state` (station, current track id, playing)
- [ ] `station.changed` (list, live, active, counts)
- [ ] `scan.progress` (folder, file, scanned, total; throttle about 120 ms as `LibraryIndexService.cs:220`) and `scan.completed` (indexed, new, cached, cancelled, elapsed)
- [ ] `library.changed` (count, tree revision)
- [ ] `folders.changed`, `playlists.changed`
- [ ] `audition.state` (track with title/artist/art, playing, position, duration; about 4 Hz)
- [ ] `mic.state` (live, sidetone, mode)
- [ ] `profile.changed` / `theme.changed`

### Paging for large libraries

- [ ] Library tracks: required (already paged, `LibraryDatabaseService.cs:320`; use FTS5 per contract).
- [ ] Queue: required. Today the whole list is copied, filtered and sorted in the UI on each render, and state like duration and count derives from it. A folder enqueue can add thousands.
- [ ] Folder tree: load children on expand. Today the whole tree is built from a full `GROUP BY` (`LibraryDatabaseService.cs:448`).
- [ ] Filesystem listings: page or stream large directories.
- [ ] Artwork: fetch per visible row by id and cache; do not inline base64 in row data.
- [ ] Saved playlists, folders, stations: no paging needed.
