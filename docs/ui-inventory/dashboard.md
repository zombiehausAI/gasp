# Dashboard parity checklist

Source: `src/Gasp.UI/UI/Pages/Dashboard.razor` (all line numbers refer to it unless noted). From reading the code; nothing was run.

Tags: **[STUB]** control does nothing real. **[BROKEN]** looks wrong in code.
`P.x` = `ProfileManager.CurrentProfile.x` (saved with `SaveProfile` unless noted). `ASC` = active station's `StationConfig`; `Mixer*` = active station's mixer; `Player` = active station's `LocalMusicPlayerService` (2228-2238).

Not covered (separate components): `AdminSettingsModal`, `StudioLibraryModal`, `UpdateBanner`, `FilePickerHost`.

## 1. Overall layout

Order: update banner and file picker host (723-724), toast (725), header (731), station bar (840), card menu panel (1227, sticky under header), column grid (1416). **No footer.**

### Global look
- [ ] UI zoom `P.UiScalePercentage` / 100 (50)
- [ ] When `P.SyncConsoleThemeWithWeb`: colours from `ThemeService.GetTheme(P.WebTheme).GetConsoleCssVariables(P.AccentColor)` (161-171); light themes add a large override set (172-716)
- [ ] Toast, bottom centre, dismiss ✕, auto-hides 9 s (725-730, 9604-9615)

### Header (731-834)
- [ ] ☰, "+ Add / Manage Cards (hidden count)", "📐 Columns: <mode>": all three toggle the card menu (733-748, 2820)
- [ ] "🔌 Plugins (enabled/total)" opens Plugins modal (750)
- [ ] Venue Profile combo: switch profile (759, 1545); 📁 opens Profiles modal (764)
- [ ] ON AIR / OFFLINE badge: click toggles broadcast (772, 2216)
- [ ] TX badge with mini level bar: click toggles broadcast (776-782)
- [ ] "⚠️ FFmpeg Missing", only if not installed (783)
- [ ] "Web Player :port ↗" and "Share Stream", only while live (792-810)
- [ ] "Current listeners N" (811, `ActiveHub.ActiveClientCount`)
- [ ] Indexing pill: scanned/total, tooltip folder + file, ✕ `LibraryScanner.CancelScan()`; only while scanning (820)
- [ ] "📚 Music Library" opens StudioLibraryModal (827); "⚙️ Settings" opens AdminSettingsModal tab `general` (830)

### Station bar (840-881)
- [ ] One pill per station: live dot, name, `/mount`, ★ if primary; click selects (843-851, 3839)
- [ ] Per pill ON AIR/OFF button: `StartBroadcast(MicService, st.Player)` / `StopBroadcast()` (852, 3866)
- [ ] Per pill ✕ remove (only if >1); stops it first; no confirmation (858, 3896)
- [ ] "+ New Station": `Station N`, mount `stationN`, BuiltInPlayer; selects it (871, 3877)
- [ ] "Selected Station: name" and "⚙️ Station Settings" = `AddCard("card-station-settings")` (875-880)

**[BROKEN]** Two broadcast paths: header/Encoding card use the UI's own `StartBroadcast` (2270); station pills use `StationPipeline.StartBroadcast`. Header `IsLive` follows only the injected `Hub` (1875-1876, 2263), not the active station.

## 2. Columns, cards, drag/drop (1416-1466, 2070-2165, 2795-2962)

- [ ] Grid of N columns, minimum 2, no upper limit via "+ Add Column"
- [ ] Widths (2795): 2 cols `1fr 1fr`; 3 cols by `P.ColumnLayoutMode`: Studio `310/1fr/340`, Equal `1:1:1`, WideLeft `420/1fr/310`, WideRight `310/1fr/440`, CenterStage `260/1fr/280`, Custom `P.CustomLeftWidth/1fr/P.CustomRightWidth`; 4+ cols `repeat(N, minmax(280px,1fr))`
- [ ] Responsive (css `gasp-premium.css`): max width 1700 (1920 at >=1800px; none for 4+ cols); <=1200px forced 2 cols; <=800px forced 1 col; gap 18; column min-height 400
- [ ] Column header: name (default "Left Deck/Right Deck", "Left Column/Center Stage/Right Console", else "Column N", 2903), card count, ✎; click to edit inline, Enter/blur saves (on change), Esc closes (1427-1443) -> `P.ColumnNames`
- [ ] Column header ✕ (if >2): cards move to the left neighbour (first column: to the new first) (1446, 2861)
- [ ] Dashed "+ Add Card" at column bottom opens card menu (1461)
- [ ] Drag cards by header within and across columns (`web/js/gasp-dragdrop.js`): handle = card header; buttons/selects/inputs/links excluded; 3px threshold; 250ms animation; dimmed dashed ghost, scaled/shadowed chosen card; saved on drop (2071)
- [ ] Collapse −/+ per card: hides everything but the header; `P.CollapsedCards` (1480; css 394-408)
- [ ] Remove ✕ per card (2102). Add goes to the column with fewest cards, appended (2110)
- [ ] No per-card resize. Only column width is adjustable (Custom sliders)
- [ ] Persist (2150): `P.ColumnCount`, `ColumnNames`, `MultiColumnCards`, `Left/Center/RightColumnCards` (legacy mirror), `CollapsedCards`
- [ ] Load (2935): `MultiColumnCards` if >=2 columns, else legacy three lists with defaults; `ColumnCount==2` or mode `DualSplit` merges right into left
- [ ] Profile switch reapplies layout, collapsed set and DJ EQ only (1623-1638)

### Card menu panel (1227-1413)
- [ ] "🔌 Plugin Manager", "Reset to Default", ✕
- [ ] "+ Add <name>" pills for hidden core cards, and separately for hidden `card-plugin-*`; "all displayed" text when none
- [ ] Remove Column (disabled at 2) / count / + Add Column
- [ ] Presets: 2 (Dual), 3 Studio, 3 Equal, 4, 5, 6 columns (1299-1330, `SetColumnCount` 2878; shrinking appends to last column)
- [ ] 3 columns only: Little-Big-Little, Wide Left, Wide Right, Center Stage, Custom Sliders
- [ ] Custom: left and right width sliders 200-550 step 10 px, live
- [ ] Column name text box per column
- Reset default (2124): col0 audio-routing, dj-eq, network-access, web-branding; col1 vu-talk, voice-fx, queue, chat; col2 encoding, media-player, soundboard; 3 cols, Studio. (Profile defaults omit network-access.)

Card ids and menu titles: 1488-1527. `card-playlist` renders the Console Player (4604), `card-multi-mixer` renders the mixer (4249).

## 3. Menus and modals

### Profiles (884-951, 1541-1638)
- [ ] Status message line; "Save Current State" (saves layout)
- [ ] Export / Import `.json` (file dialogs; `ExportProfile`, `ImportProfile` then switch)
- [ ] Save As New: name + Create (`DuplicateProfile`, then switch)
- [ ] List: ✓ active, Switch, 🗑 delete (not "Default"; active deletion falls back to Default; no confirmation)

### Share Broadcast (954-1065)
- [ ] Localhost, LAN, Internet URL rows: click/Open, Copy ("Copied!" 2 s)
- [ ] UPnP state line + Refresh
- [ ] Media player URL `<LAN>/<P.StreamMountPoint>` + Copy

### Plugins (1068-1138)
- [ ] Empty state; per plugin name, Python tag, ACTIVE/DISABLED, version, author, ON/OFF (`TogglePlugin`)
- [ ] Open Plugins Folder, Rescan (`ReloadPlugins`), Done

### FFmpeg (1141-1224, 9657-9711)
- [ ] Auto-opens at startup or on start if missing
- [ ] Install command + Copy; "Open Terminal with Command" (spawns terminal, or notice on daemon); flatpak hint; ffmpeg.org link; Check Again (closes after 1.8 s on success); Dismiss

### Keyboard
- [ ] No global shortcuts. Only: Enter/Esc column rename (1434); Enter in blacklist (6235), assign nickname (6290), chat send (6350), bin add (8422), green room send (8600)
- [ ] Mouse only: double-click library row plays (5061)

## 4. Live updates

| Rate | What | Lines |
|---|---|---|
| 50 ms | VU needles, L/R/mic bars + dB text, stream TX badge, topbar TX fill; feeds dead-air level; peak listeners | 1929-1947; js `setStreamOutLevels` |
| 1 s | full re-render (listeners, windows list, positions, GR meters, scheduler countdown, listener table, relay state); lyrics file read; web server watchdog restart | 1893-1926 |
| 1 s | dead-air countdown; scheduler check; voice-track timer | services; 8991 |
| 2 s | "Copied" labels revert | 9551 |
| event | metadata, chat, green room, reactions, history, queue, poll, decks, player track/position/playlist, relay, stations, plugins, scan progress, broadcast state, AI speak failure | 1737-1765 |

Meter maths (js): needle -45 deg to +40 deg, `level^0.52`, rest if <=0.002. Bar `level^0.65`; text `-inf dB` if <=0.0005, floor -60. TX badge: live+audio(>0.005) "TRANSMITTING TO STREAM", live "STREAM READY (SILENCE)", else "OFF-AIR (PREVIEW MONITOR)". Topbar fill: average, min 8% when live, 0 when off.

**[BROKEN]** Several events are subscribed only on the default (DI) instances, not the active station: reactions, history, queue (1741-1745). Chat and, after a station switch, player events are rehooked (3839-3864), but `Dispose` unhooks `LocalPlayer` only (3959).

## 5. Cards

Every card has drag header, collapse, remove.

### card-audio-routing: Multi-Input Audio Mixer (4249-4602)
Header
- [ ] "N In -> 1 Out" (5 + custom); ⚙ Devices & Virtual Sink drawer; ↻ refresh windows/devices (2442)

Drawer (4289)
- [ ] Output device combo -> `P.CaptureDeviceId/Name` ("" default), restarts capture (1986)
- [ ] "Reset App Volumes" -> `LocalAudioRouting.UnmuteAllSessions`, `P.MuteAppLocally=false`
- [ ] "Sound Settings" -> `VirtualDeviceService.OpenAppVolumeSettings` (runs on engine machine)
- [ ] "Setup Virtual Device": `InstallVirtualCableAsync`, select sink, open mixer, status text, ACTIVE badge (2464). `RestoreOriginalAudioDevice` (2514) has no button

CH1 Microphone
- [ ] ON AIR/MUTED badge; gain readout; "0 dB"; Muted/Live (`ToggleMicState`)
- [ ] Gain -12..+12 step 0.5 dB -> `DjEq.MicGainDb`
- [ ] Mic device combo ("" default; virtual ones flagged ⚠️) -> `P.SelectedMicrophoneId/Name`, `MicService.StartCapture`
- [ ] Low Cut 80Hz -> `DjEq.MicLowCut` (**[BROKEN]** skips `RecalculateFilters`, unlike EQ card)

CH2 Application Audio
- [ ] Badge Smart Takeover / Simultaneous; % readout; "100%"; mute (restores previous)
- [ ] 0-150 % -> `ASC.AppStreamVolume`, `Mixer.AppVolume`, `P.AppStreamVolume` (2777)
- [ ] Source combo: System Audio (0), saved-but-absent app, "Currently Playing Audio" group, "Available Applications" -> `P.TargetProcessId/Name`, capture + MPRIS (1950)
- [ ] Takeover ON / Mix Both -> `P.AutoTakeoverLocalPlayback`

CH3 Local DJ Player
- [ ] Track label (uses default `LocalPlayer`, controls use `Player` **[BROKEN]**); 100 %; mute; volume 0-1 step 0.05 (`Player.Volume/IsMuted`)

CH4 Soundboard & SFX
- [ ] **[STUB]** volume 0-150, 100 %, mute: `SoundboardVolumePercentage` is never applied

CH5 Remote DJ Relay
- [ ] Volume 0-1.5 step 0.05 -> `Mixer.RelayVolume`; 100 %; mute (not saved)

Custom line-in (4548, 4598)
- [ ] **[STUB]** "+ Add Line-In Channel": name, mute, 0-150, device combo, ✕; UI memory only, no audio

### card-dj-eq: Pro DJ Mixer & EQ (6835-7153, 9972-10211)
All in `Mixer.DjEq`, saved to `P.DjEq`.
- [ ] 3-Band / 10-Band buttons + mode badge (`Is10BandMode`)
- [ ] Preset combo (8, table 9973; also resets kills and colour filter) -> `P.DjEq.ActivePreset`
- [ ] EQ ON/BYPASS (`EqBypass`); LIMITER (`SoftLimiterEnabled`)
- [ ] Response curve, 48 points, ±12 dB, labels 31..16k (`CalculateResponseCurve`)
- [ ] Music: MUTE; trim -12..12/0.5; pan -1..1/0.05 + C; width 0..2/0.05 + 1x, MONO(<0.2)/STEREO/WIDE(>1.2)
- [ ] Mic: 80Hz toggle; gain -12..12/0.5; pan -1..1/0.05; TALKING/MUTED
- [ ] 3-band: High/Mid/Low -26..6/0.5 dB with kill buttons (moving fader clears kill; "-inf dB"); colour filter -100..100/2 (LPF < -1, HPF > 1), Reset
- [ ] 10-band: vertical -12..12/0.5 at 31,63,125,250,500,1k,2k,4k,8k,16k; Reset Flat
- [ ] Master: gain -12..6/0.5; balance -1..1/0.05 + C
- **[BROKEN]** 3/10 switch tests primary `Mixer`, not active (7018)

### card-audio-processor: Broadcast Sound Processor (7155-7271)
`Mixer.SoundProcessor`; no save from this card.
- [ ] ACTIVE/BYPASS (`IsEnabled`) + badge
- [ ] Preset: WarmFmRadio, ClubPunchBass, CrispTalkRadio, LateNightSmooth, PristineDigital (`ApplyPreset`)
- [ ] Meters: limiter GR (0-12 dB bar), Low/Mid/High GR (refresh only 1 s)
- [ ] Drive -6..10/0.5 dB; Target -22..-10/1 LUFS; Ceiling -3..-0.1/0.1 dB; Stereo 0.5..1.8/0.05

### card-vu-talk: Master Broadcast & VU (5116-5275)
- [ ] Twin analog VU dials (-20, -8, 0, +3)
- [ ] Push to Talk / Push to Mute -> `P.MicControlMode`, `Mixer.ControlMode` (2337)
- [ ] Big round button TALK/LIVE/MUTED + subtitle; click = latch/toggle, hold = momentary (2357-2393; mouse + touch)
  - **[BROKEN]** release after a hold also fires click, so hold-to-talk appears to latch
- [ ] Hear Myself -> `MicService.IsMonitoring`, `P.MicMonitoring`
- [ ] Test Mic (off-air) -> `MicService.IsMicTestMode` + warning banner
- [ ] "Stream Broadcast Out" L/R bars, ticks -40..0, mic bar, TX badge

### card-voice-fx: Phone-In Line (5277-5298)
- [ ] "Line: Status" + CONNECT/DISCONNECT: only `ToggleMicState` (no phone line, no status)
- [ ] Voice FX combo: Normal Mic + `EffectLoader.AvailableProviders` -> `MicService.CurrentEffect`, `P.SelectedVoiceEffect`

### card-console-player (4604-4939)
Header
- [ ] Station combo (selects station globally); "N in queue"; 🎧 Monitor ON/OFF (`Player.EnableLocalMonitor`)

Playlist bar
- [ ] Saved playlist combo (`ListSavedPlaylists`, `LoadPlaylist`); Save (`.m3u/.json`, default `Playlist_yyyyMMdd_HHmm`); Load (`.m3u/.m3u8/.json`); 🔄; + Add files (multi-select)

Transport
- [ ] Cover art, title, artist • album, playing bars
- [ ] Elapsed, seek slider 0..duration/1 (applies on release), remaining
- [ ] Previous, Play/Pause (fades), Stop, Next (cut), FADE NEXT (forces crossfade on; plays if stopped)
- [ ] Shuffle; Repeat Off -> All -> One; X-Fade toggle with seconds; ⚙ panel; mute icon; volume 0-1/0.05
- [ ] ⚙ panel: X-fade 1-10/0.5 s; Fade In/Out enable; fade in 0.5-5/0.5; fade out 0.5-5/0.5
- [ ] CUE CURRENT TO [A]/[B] (`CueTrackToDeck`, see dual deck stub)

Tabs
- [ ] "Up Next (n)": next 8; #, REQUEST tag, title, artist, duration; Fade, ▲, ▼, ✕; empty text
- [ ] "Requests & Song Switcher": instant search title/artist/album (25; 15 when empty), Clear; Play Next (`MoveTrack` to current+1, marks REQUEST), Fade Now
- [ ] "⛶ Studio Library"

### card-playlist-manager: Music Library (4941-5114)
- [ ] Station combo; "N tracks"
- [ ] Scan banner with file, n/total, Cancel (3475-3515; `Player.AddDirectoryAsync` recursive)
- [ ] Studio; + Add Files; Add Folder; Save; Load; 🗑️ clear (no confirmation); X-Fade toggle; instant filter
- [ ] Pages of 50, "Showing a–b of n", Prev/Next, "+ Enqueue All" (filtered)
- [ ] Row: #/▶, title, artist • album, reaction badge, duration; click number/title/duration or double-click = `PlayTrack`; +Q, [A], [B], ✕

### card-media-player (5469-5627)
- [ ] Album art (base64 or URL), title, 🔍 Google search, artist, extra
- [ ] Reaction counts 👍❤️👎; Clear Current (`Reset`); All Songs (n) toggle; History (n) toggle; Clear History
- [ ] History list (100): Google links, per-track reactions, time, 🗑 (`RemoveTrack` + `BroadcastHistoryUpdate`)
- [ ] Reactions list per song key, 🗑 `ResetSong`
- [ ] Progress bar, click to seek (`MetadataService.SeekAsync`); shows remaining `-m:ss`, else elapsed
  - **[BROKEN]** seek ratio assumes width 260px (3193)
- [ ] Previous / Play-Pause / Next via MPRIS only (3082-3096), even when the local player supplies the displayed track

### card-queue: Song Requests (5300-5382)
- [ ] Count badge; ON/OFF (`ASC.EnableSongRequests`, `P.EnableSongRequests`, `BroadcastBrandingUpdate`, 9766); Clear All
- [ ] Paused banner + Resume; empty state
- [ ] Row: ▲▼ (`MoveUp/Down`), #, query, dedication, time, status; ✓ Accepted, ✗ Declined, 🗑 remove

### card-chat: Live Station Chat (6187-6383, 9214-9475)
- [ ] ACTIVE/PAUSED badge; "Clear" (header) and "Clear Chat" (same action, no confirmation)
- [ ] Enable switch -> `P.EnableChat` + `ASC.EnableChat`, `NotifyStatusChanged`
- [ ] Blacklist (n): add (Enter), chips with ✕ -> `P.NicknameBlacklist`
- [ ] Bans (n): nickname, id, Unban -> `P.BannedUsers`, `UnbanUser`
- [ ] Messages (cap 100, 260px, autoscroll): sender colour, DJ tag, time, emoticon conversion, ✕ delete
- [ ] Click sender: inline assign-nickname panel (`AssignNickname`)
- [ ] 🚫 Ban (`BanUser` + profile)
- [ ] Input (live emoticon conversion), emoji picker (32, 9207), Send/Enter as `P.HostName` or "DJ"

### card-station-manager (3985-4069)
- [ ] Channel count; per station: dot, name, ★ Root, mount; Monitor; ON AIR/GO LIVE
- [ ] Direct stream URL (public base/mount), Copy, ↗ Web (`?station=`), ★ Make Root (`SetPrimaryStation`), 🗑
- [ ] "+ Add New Radio Channel"

### card-station-settings (4071-4192)
- [ ] Channel combo (= select station)
- [ ] Display name, mount, genre, tagline (applied on Save: `ApplyConfig` + save profile)
- [ ] Source mode: BuiltInPlayer, ProcessLoopback, AudioDevice, SystemMix, IcecastIngest (no ingest password, app or device fields here)
- [ ] Format MP3/AAC/FLAC/OGG; bitrate 64/128/192/256/320 (save immediately)
  - **[BROKEN]** "Ogg" is not in `AudioFormat` (Mp3, Aac, Opus, Flac); Opus missing
- [ ] Enable chat / requests / history checkboxes
- [ ] Set as Root (disabled if root); Delete Station; Save Settings

### card-encoding (5384-5467)
- [ ] MP3/AAC/Opus/FLAC -> `ASC.AudioFormat`, `P.AudioFormat`, live `Transcoder.SetFormat`
- [ ] Bitrate pills: MP3 96/128/192/256/320; AAC 64/96/128/192/256; Opus 32/64/96/128/160; FLAC "Lossless"
- [ ] Custom 16-512 + Set
- [ ] Server port 1024-65535 + Set Port (see network card); "Current"
- [ ] Status badge (click toggles); Start/Stop button
- [ ] Broadcast on Open -> `P.BroadcastOnOpen`

### card-network-access (5931-6185)
- [ ] Network Broadcasting -> `P.EnableNetworkAccess` (in `Gasp.Core` only gates UPnP mapping)
- [ ] UPnP -> `P.EnableUpnpPortForwarding` + map/unmap
- [ ] Port input, Apply, presets 9696/8080/8000/9000/5000, status text; apply = unmap, save `P.Port`, restart server, remap (3116)
- [ ] Restrict to Local Network -> `P.RestrictToLocalNetwork` (no effect in 1.1.1, contract section 7)
- [ ] Mount path input + presets stream/live/radio/station -> `P.StreamMountPoint` (empty = stream)
- [ ] Local / LAN / Internet URLs: click, Open, Copy
- [ ] Custom public host -> `P.CustomPublicUrl`, Reset; Use HTTPS; Reverse Proxy (drops port) (URL rules 9479-9525)
- [ ] VLC endpoint (outside URL/mount) + Copy
- [ ] UPnP status + Refresh (public IP + remap)

### card-web-branding (5664-5929)
Every edit saves immediately, copies name/title/show/host/genre/tagline to the primary station, sets `P.NavLinks`, calls `BroadcastBrandingUpdate` (3065).
- [ ] StationName, PageTitle, ShowTitle, HostName, GenreTag
- [ ] BannerUrl: Open Assets Folder, Remove, preview (via `localhost:port/api/banner`)
- [ ] LogoUrl: same, round preview (**[BROKEN]** relative `/api/logo`, 5738)
- [ ] Theme pills (`GetAvailableThemes`, sets theme + accent); Refresh; Open Themes Folder
- [ ] Sync console theme; Dynamic backdrop; Allow song requests
- [ ] Accent colour picker + Red/Cyan/Purple/Green/Amber
- [ ] Nav links: add, label, URL, delete -> `P.CustomNavLinks`
- [ ] Visualizer reactors: show checkbox, Set Default (`P.DefaultVisualizerMode`), delete custom; add emoji/label/base (bars, wave, spectrum, pulse)
- [ ] Song history: switch; max 5/10/15/20/25/50 or 1-100 (`P.SongHistoryLimit`); Clear
- [ ] ScheduleDescription, BroadcasterBio, SocialDiscord/Twitch/Twitter
- [ ] Save & Apply Branding

### card-polls (4194-4247, 3017-3045)
- [ ] Active: question, total, option bars with % (votes), End Poll (`StreamServer.EndPoll`)
- [ ] Else: question + 2 options, Launch (disabled until filled; `CreatePoll`); Track Battle (current vs previous)

### card-plugins (6385-6456)
- [ ] Active count; rescan; open folder; per plugin switch; empty state (mentions `.dll`; rewrite is Python only)

### card-ai-dj (7273-7795, 2538-2742)
Service `AiHost` (voice and brain settings persist in the service).
- [ ] READY / ON AIR SPEAKING badge; drawers DJ Brain, Cloned Voices, Voice Settings (one at a time)
- [ ] Persona buttons: Sultry, Rock Jock, Hype Top-40, Chill Lo-Fi, Retro 80s (`ApplyPersona`); plus cloned profiles, downloaded Piper models, Kokoro voices; active voice line
- [ ] Voice: installed voice combo (labelled "Windows TTS"), rate -5..5, volume 20-100/5
- [ ] Brain: provider (SmartTemplates, OllamaLocal, CloudApi); vibe (4); Ollama model combo or text + Scan; cloud model; Open AI Settings (modal tab `ai`); Save
- [ ] Clone: name + audio path (typed text) + Save (`CreateProfileAsync`); list with Select, delete
- [ ] Quick: Banter Now (`GenerateLinerAsync` then speak; fallback reason), Announce Song, Station ID, Time Check, Chat Shoutout
- [ ] Prompt presets: combo, Save, New (inline name), Delete (keeps >=1), Reset; 6 defaults; file `~/.gasp/ai_dj/custom_prompts.json`
- [ ] Tag buttons {StationName} {TrackTitle} {Artist} {Time} {RequesterName}; script textarea
- [ ] Cue Over Next Intro (`PendingNextTrackLiner`); Speak Live Now; status line
- [ ] Banter schedule (7 options, `BanterSchedule`); BANTER ON/OFF (`AutoAnnounceEverySong`)

### card-dual-deck (7797-7903)
**[STUB]** `DualDeckMixerService` holds state only; nothing here consumes it for audio.
- [ ] Deck A/B: PLAYING/CUED/STOPPED, title, artist, Play/Pause, CUE, Stop, pitch ±8 %/0.1 + 0 %
- [ ] Crossfader -1..1/0.01 with gain %; curve buttons (`CrossfadeCurve`); auto crossfade 4 s

### card-event-scheduler (7905-7980, 8938-8982)
- [ ] ARMED/STANDBY, "Next: m s"
- [ ] List: name, action, timing, next run; ⚡ Fire; ✕
- [ ] Add: name; action PlayJingle/PostChatMessage/SwitchTheme/TriggerPoll; Hourly/Daily/Interval; payload
- **[BROKEN]** no time/interval inputs (always :00, 12:00 daily, 30 min); no enable toggle (built-ins stay disabled); events not saved (`P.Scheduler` unused)
- **[STUB]** PlayJingle does nothing

### card-voice-tracking (7982-8046, 8984-9016)
**[STUB]** nothing is recorded.
- [ ] Info box, transition diagram; ducking -24..-6 dB; ramp 0.5-4 s; Record/Stop with seconds; Audition (empty); Commit (adds to invisible `PlaylistTracks`)

### card-multi-encoder (8048-8136)
**[STUB]** except status and port.
- [ ] MP3 row (hardcoded 128 kbps) STREAMING/STANDBY; AAC 64 ON/OFF; FLAC ON/OFF; external relay LINKED/OFF with host, port, mount, password. Nothing is used or saved

### card-listener-inspector (8138-8208)
- [ ] Active now, peak (UI session), format (**[BROKEN]** always "MP3 <bitrate>k")
- [ ] Table IP, duration, MB, Kick (`DisconnectClient`); empty state

### card-silence-recovery (8210-8276)
`DeadAirService`; not saved (`P.DeadAir` unused).
- [ ] Banner state + countdown; status; incidents count
- [ ] ARMED/DISARMED; timeout 3-30 s; Reset Watchdog
- **[STUB]** `DeadAirTriggered` has no subscriber: no recovery action or alarm

### card-rotation-rules (8278-8478, 9018-9202)
`P.RotationRules`.
- [ ] ARMED/BYPASSED (`Enabled`)
- [ ] 4 bins (heavy/medium/gold/sweepers) with counts, select, rename
- [ ] + Now Playing, + Import Playlist, Clear; list with remove; add "Artist - Title" (Enter)
- [ ] Artist separation 15-180/5 min; track separation 30-360/15; clockwheel template text; status line
- [ ] Generate 1-Hour Clock Sequence
- **[BROKEN]** Generate and Import use `PlaylistTracks`, a hardcoded demo list (1702) that no card displays; rules/template are not enforced here; "+ Add" adds fixed placeholder titles for empty bins

### card-stream-relay (8480-8731, 8749-8871)
`RelayService`.
- [ ] Disconnect alert (dismiss); on disconnect host volume 100 %, relay 0 (8784, primary mixer)
- [ ] TALKBACK toggle (`Mixer.TalkbackActive`); Hand-Off to Guest / Take Back (`StartB2bCrossfade` 8 s); host/guest %
- [ ] Green room: Pop Out / Open window (`/greenroom?pin&name&host=1&auto=1`); PIN edit (empty = party4242) -> `P.GreenRoomPasscode`; 🎲 `djNNNN`; Copy DJ Invite; messages (50); send (also to remote rooms)
- [ ] Streams: avatar, name, GASP PEER, GREEN ROOM, health + buffer s, URL; CUE; LIVE/CONNECTING/OFFLINE; CONNECT/DISCONNECT; delete
- [ ] Remote track + Track Passthrough; Web Passthrough (Gasp peers); gain 0-1.5/0.05, mute; fade-in 0-10 s; status text
- [ ] Add: URL, label, mode (ReencodedMix/RawPassthrough), PIN; added disabled (fade-in fixed 3 s)

### card-soundboard (5629-5662, 3202-3426)
- [ ] Airhorn, Applause, Rimshot, Bleep, Vinyl, Laser (synthesised in UI, 3249)
- [ ] Custom sounds: button + ✕ -> `P.CustomSounds`; add name + typed `.wav` path (placeholder is a Windows path)
- Note: injected into broadcast only when a specific app is the source (3206); always played locally (`paplay`)

### card-plugin-lyrics (6458-6491)
- [ ] Track line, current lyric (from `~/.gasp/obs/lyrics.txt`, 1 s; written by the C# LyricsTicker plugin), copy path, open OBS folder

### Plugin config cards (6493-6833, 9778-9932)
JSON in `~/.gasp/plugins/<name>_config.json`, read at startup, written on Save; no plugin is signalled. Consumers are C# plugins (to be ported or dropped).
- [ ] twitch: channel, bot user, prefix, OAuth (password), request commands; "Save & Reconnect" (**[STUB]** reconnect)
- [ ] discord: webhook, name, announce tracks, announce on-air; Send Test (UI posts HTTP itself); Save
- [ ] lastfm: API key, session key (password), trigger 30-90/5 %; Save
- [ ] obs: now-playing preview, ON AIR tag, URL `http://localhost:<port>/overlay`, Copy (**[BROKEN]** no `/overlay` route in `Gasp.Core`)
- [ ] jingle: 4 trigger buttons (**[STUB]**), auto-rotate 0-60/15 min, Save
- [ ] midi: device name; read-only CC/note map; Save
- [ ] archiver: recording/standby from `IsLive` (display only), extension, output folder, Open Folder, Save
- [ ] logger: last 15 of 40 tracks (UI memory, filled from MPRIS only), count, Export CSV (`~/.gasp/broadcast_history.csv`, opens folder), Clear
- [ ] streamdeck: `ws://127.0.0.1:<port>`, Test On-Air Key, Test Mic Mute Key, Save

## 6. Engine logic in this file that must move to the daemon

- [ ] Startup: restore muted apps, restore mic/effect/control mode/monitoring/target app/capture device, start capture and mixer, start web server, broadcast-on-open, public IP refresh (1718-1891)
- [ ] 1 s watchdog restarting the web server; target-app auto-reconnect by name (1895, 2186)
- [ ] Now-playing state: MPRIS vs local-player priority, position extrapolation, art fallback (1771, 2027, 3155-3189, 3529-3684)
- [ ] On-air track resolution for AI DJ (3546-3644); `AiHost.OnGetLiveTrackInfo/OnGetStationName` callbacks, `OnTrackStarted` (1766, 2044, 3540)
- [ ] Broadcast start/stop pipeline (2270-2335); mic PTT/latch/monitor/test capture lifecycle (2337-2428)
- [ ] Capture device/process changes, virtual sink setup (1950-2014, 2449-2524)
- [ ] Station switch/add/remove, mixer handover (3839-3914)
- [ ] Format, bitrate, port change + UPnP (2964-2984, 3116-3153, 9589)
- [ ] Volume, mute-restore, DJ EQ apply/save and preset table (2771-2793, 9972-10193)
- [ ] Soundboard synthesis, WAV decode/resample, playback (3202-3426)
- [ ] Public/LAN URL building (9479-9525)
- [ ] Branding save: station copy + push (3065); song-request enable (9766); chat ban persistence (9334-9356)
- [ ] Scheduled event execution (8960); dead-air level feed and peak listeners (1936-1939)
- [ ] Relay disconnect fallback; green room host send and remote fan-out; 50-message buffer (8784-8835)
- [ ] Rotation bins and clockwheel generation (9031-9202); request-to-play-next (3742)
- [ ] Session track log + CSV (2039, 9954); lyrics file read (1913)
- [ ] Plugin config files, Discord test (9839-9916); AI prompt presets file (2556-2703)
- [ ] All `Process.Start`, clipboard, folder and dialog actions split: open URL/copy on UI machine; folders, terminal, sound settings, file paths refer to daemon machine (9551, 9604-9695)

## 7. Control API needed by this page

### State (snapshot + change events)
- [ ] Profile (all `P.*` above) and profile list
- [ ] Stations (config, live, primary, active, listeners, monitor)
- [ ] Now playing (title, artist, album, art, duration, position, playing, source)
- [ ] Mixer (mic live, control mode, volumes, mutes, talkback, DJ EQ + curve, processor settings)
- [ ] Windows/apps (with playing-audio flag), capture devices, mics, voice effects, virtual sink status
- [ ] Player queue (index, modes, fades, saved playlists), decks
- [ ] Chat, green room, requests, reactions, history, poll
- [ ] Listener clients, peak; network (LAN/public IP, UPnP); FFmpeg status/install command
- [ ] Plugins, themes, scheduler events, dead-air state, relay streams, AI DJ (voices, profiles, brain, prompts, speaking, generating)

### Events
- [ ] `meters` ~20 Hz (L, R, mic, live); processor GR (1 Hz today)
- [ ] broadcast/stations changed; metadata; position; queue; playlist
- [ ] chat posted/removed/cleared/banned/status; green room message
- [ ] requests, reactions, history, poll, decks, scheduler, dead air, relay status/disconnected
- [ ] plugins changed; library scan progress/done; device/window list changed; AI speak failed; lyric line; host notice/error

### Operations
- [ ] profile: list, load, save, duplicate, delete, import, export; patch settings/layout
- [ ] station: add, remove, update, select, set primary, start, stop, monitor
- [ ] broadcast: start, stop, set format/bitrate, set port
- [ ] audio: refresh devices, set source app/device/mic/effect, mic mode/down/up/toggle/monitor/test, channel volumes/mutes, unmute all, set up/restore virtual sink, open sound settings
- [ ] eq: set field, mode, preset; processor: set field, preset
- [ ] player: play/pause/stop/next/prev/seek/fade-to/move/remove/enqueue/clear, modes and fade times, add files/folder (+cancel), save/load/list playlist
- [ ] mpris: play-pause, next, previous, seek
- [ ] deck: cue, play, stop, pitch, crossfader, curve, auto-fade
- [ ] chat: send, delete, clear, ban, unban, blacklist add/remove, assign nickname, enable
- [ ] requests: enable, status, move, remove, clear; reactions: reset current/song; history: remove, clear, enable, limit
- [ ] poll: create, end; listeners: kick; network: refresh, UPnP toggle
- [ ] branding/theme/reactor/nav-link updates; themes refresh; asset/banner/logo fetch
- [ ] sounds: play, add, remove
- [ ] scheduler: add, remove, fire; dead air: arm, threshold, reset
- [ ] relay: add, remove, enable, cue, update, talkback, B2B fade; green room: send, set/random passcode, invite URL
- [ ] rotation: toggle, bin edit, separation, template, generate
- [ ] ai: persona/voice/rate/volume, brain config, scan models, generate, speak, cue liner, schedule, clone add/delete, prompt CRUD
- [ ] plugins: toggle, rescan, config get/set, test webhook; FFmpeg re-check
- [ ] remote file browsing for every picker (profile, playlist, audio files/folder) and typed paths (sounds, voice sample, recordings folder)
