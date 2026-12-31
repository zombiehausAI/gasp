# Dialogs, components, window and tray: parity checklist

Paths are relative to `src/`. From reading the code at the current tree; nothing was run.
`ASM` = `Gasp.UI/UI/Components/AdminSettingsModal.razor`.
Not covered here: `StudioLibraryModal.razor`, `Dashboard.razor` (including its inline modals).

**Broken / Stub** mark current behaviour that does not work. Parity means matching the intent, not the defect (confirm with the user first).

Control API names below are proposals; no API is designed yet. `ev:` = daemon-to-UI event.

## App shell (`Gasp.UI/UI/App.razor`)

- [ ] Single route, Dashboard. Not-found text "Sorry, there's nothing at this address." (6-11); no Qt equivalent needed.
- [ ] `IsLocalClient` flag cascaded to all components (1, 17): true when the UI is on the daemon's machine. Daemon derives it from loopback peer (`Gasp.Daemon/Pages/_Host.cshtml:18`). API: `session.info` -> `{local, hostname, version}`.

## Application Settings modal (ASM)

Opened from the header "Settings" button (`Dashboard.razor:830`) and an AI DJ card button that asks for the `ai` tab (`Dashboard.razor:7551`).

- **Broken:** `InitialTab` is read only in `OnInitialized` (ASM:613-615), which runs at Dashboard first render, so the `ai` request is ignored. The last tab used is shown.
- [ ] Width max 680, height max 85vh, scrolls. Title + subtitle, gear icon.
- [ ] Close by X (29), "Done" (592) or backdrop click (19). All call `Close` (731), which saves the AI config.
- [ ] Six tabs (34-52): General & Scaling, AI & LLM (purple active colour), Updates, Remote Daemons, Audio Driver, Logs & Diagnostics.

### General & Scaling (56-107)

- [ ] Scale slider 80-200, step 5, applies live, percentage readout (68). Clamped, saved to `UiScalePercentage` (743).
- [ ] "Reset (100%)" (72); presets 80/100/110/125/150/175/200, current one highlighted (76-77).
- [ ] "System Tray Behavior on Close" combo: Minimize to Tray / Prompt Every Time / Exit (90). **Stub:** `CloseMode` is saved but nothing reads it; closing always exits (`Gasp.App/Program.cs:90-101`).
- [ ] "Broadcast on Launch" checkbox (102, 750). In the rewrite this is a daemon-startup setting.
- API: `settings.get/set {BroadcastOnOpen}`. Scale, CloseMode and window geometry are per-window preferences; store them client-side (decision needed; today they live in the daemon profile).

### AI & LLM (108-430), service `AiDjBrainService`

- [ ] Provider combo: Smart Presets / Ollama / Cloud API (123); saves on change. Active provider's box gets a purple border.
- [ ] Ollama: base URL (148), model combo if models detected else text field (155-168), "Detect Local Models" (139-141, `RefreshOllamaModelsAsync`), found-models line or hint (172).
- [ ] Cloud: API key, masked (192); endpoint (201); model ID (208); presets Groq / OpenAI / OpenRouter set endpoint+model (218-228).
- [ ] "Save AI Settings" + status text (425, 725). Footer shows `~/.gasp/ai_dj/brain_config.json`. Every field already autosaves.
- API: `ai.config.get/set`, `ai.ollama.models`. Never return the cloud key; return `hasKey` and accept writes. The detect call must run on the daemon.

#### Piper TTS (232-331), `PiperVoiceService`

- [ ] "Auto-download in background" checkbox (249, `SetAutoDownload`).
- [ ] Engine-missing amber box (255-275): install progress/error text, "Install voice engine" (disabled without Python 3; `InstallEngineAsync`), else "Installing...". Ready line otherwise.
- [ ] Voice list (279): name, gender badge, "Ready for On-Air" / "Downloaded, engine needed", description, "~35 MB", per-voice progress bar + percent (298), Delete (312, no confirm) or Download (319, `DownloadModelAsync`).

#### Kokoro-82M (335-418), `KokoroVoiceService`

- [ ] Status: Engine ready / Engine not installed / Python 3 not found (~345).
- [ ] "Install voice engine" box when files are present but Python modules are not (350-366, `InstallPythonDepsAsync`).
- [ ] "1-Click Setup & Download (~115 MB)" (409, `DownloadEngineAsync`), progress bar (388), or "Remove" (402, `DeleteEngine`, no confirm).

API: `tts.status` (engines, voices, flags), `tts.setAutoDownload`, `tts.installEngine {engine}`, `tts.downloadVoice {id}`, `tts.deleteVoice {id}`; `ev: tts.status` with progress (today `OnStatusChanged`, ASM:613-640). Daemon: downloads, venv install, synthesis, progress state.

### Updates (431-480), `IUpdateService`, `UpdateCoordinator`, `AppRestartService`

- [ ] "INSTALLED VERSION vX.Y.Z"; "Check for Updates" with busy state (439, 767). **Broken:** spinner classes are Bootstrap, which is not loaded (441).
- [ ] Result: up-to-date (green) or "Update check failed: ..." (471, 772-776).
- [ ] Update box (449-470) by phase: Downloading (bar + %), Installing (indeterminate), Installed (restart text names daemon or gasp; "Restart now"; restart error), Available/Failed ("Download & install", error text).
- [ ] Footnote: background checks only notify.
- API: see Update banner. The rewrite has two installs to update (daemon and a possibly remote UI); decide whether the UI shows both versions.

### Remote Daemons (481-551), `ConnectionStore`, `RemoteConsoleLauncher`

Connections are saved on the computer showing the UI, so this stays **client-side** in Qt.

- [ ] Daemon-hosted banner naming the machine (484-493). A remote viewer sees "Nothing to configure here" (494). With a native UI the store is always local, so the remote-viewer case goes away.
- [ ] Intro text with `gaspd key add <name>`; empty state (502).
- [ ] Per connection (505-533): name, "THIS COMPUTER" badge, URL; Open (701), Test (694), Edit (667), Remove (718, no confirm).
- [ ] Plain-HTTP-over-network warning (519, `ConnectionStore.cs:105`).
- [ ] Status line, green/red (522, 642); success text "Connected to gasp {ver} as key '{name}'".
- [ ] Untrusted certificate: show SHA-256, explanation, "Trust this certificate" pins it and retests (525-528, 647).
- [ ] Add/Edit form (536-546): name, address, masked key; Add/Save (disabled while busy), Cancel when editing; errors inline; auto-test after save (671-692). Edit keeps `IsLocal` and the pinned cert; changing the URL drops the pin (`ConnectionStore.cs:68-71`).
- [ ] Open = test first, then new window (`gasp connect <id>`, `ConnectionStore.cs:189-204`). Multiple windows at once.
- UI-side: URL normalisation, default port 9697 (`ConnectionStore.cs:90-100`), file written 0600 (177-182). Daemon API used: `GET /_gasp/whoami` (123-160). Qt gets pinning natively via `QSslSocket`.

### Audio Driver (552-571), `VirtualAudioDeviceService`

- [ ] Heading "VB-Audio Virtual Cable Setup" and text: Windows wording, wrong for Linux (555).
- [ ] "1-Click Virtual Audio Setup" (561, 782): creates the sinks; shows result message. API: `audio.setupVirtualDevices` -> `{ok, message}`.
- [ ] "Restore Physical Speakers" (562, 790): sets default sink back (`VirtualAudioDeviceService.cs:96`). API: `audio.restoreSpeakers`.
- [ ] "Open Audio Mixer" (563, 796): launches pavucontrol/pwvucontrol/GNOME/KDE settings (`VirtualAudioDeviceService.cs:159`). On a remote daemon it opens on the wrong screen; run it client-side and only when local.

### Logs & Diagnostics (572-590)

- [ ] Monospace view (max height 250) of `~/.gasp/crash.log`; Refresh (577, 800); location label; "Clear Logs" (586, 815, deletes, no confirm).
- Note: only the desktop app writes `crash.log` (`Gasp.App/Program.cs:103-111`); I saw no writer in this path for `gaspd`. The daemon should log to it (or journald).
- API: `logs.get {tail}`, `logs.clear`.

## Update banner (`Gasp.UI/UI/Components/UpdateBanner.razor`)

Placed above the header (`Dashboard.razor:723`). Cyan-tinted strip (line 8).

- [ ] Visible when `NotificationVisible` (`UpdateCoordinator.cs:45-50`).
- [ ] Available: "gasp vX is available (you have vY)", "Download & install", "Later" (11-16).
- [ ] Downloading: progress bar + % (17-21). Installing: indeterminate (22-25).
- [ ] Installed: "Restart now" (restart error in red), "Later" (26-34, 53-55).
- [ ] Failed: error, "Retry", "Later" (35-40).
- [ ] "Later" defers per version, persisted in `update-state.json` (`UpdateCoordinator.cs:90-98`); Installed dismissal is session-only. Still installable from Settings.
- Daemon: first check after 8 s then every 6 h (`UpdateCoordinator.cs:15-16, 52-65`; started by the banner today, line 49, so the daemon must start it itself), download, run `install.sh`, restart (`AppRestartService.cs`; daemon supplies `CustomRestart`).
- API: `update.state` `{phase, current, latest, progress, error, deferred}`, `update.check`, `update.install`, `update.defer`, `update.restart`; `ev: update.state`. UI must handle the disconnect and reconnect on restart.

## File / folder picker (`FilePickerHost.razor`, `RemoteFilePicker.cs`)

Today: desktop uses zenity/kdialog (`Gasp.Core/Linux/NativeDialogs.cs`, `NativeFilePicker`); a daemon-hosted UI uses this in-page browser. **Rewrite: always browse the daemon's files**, so build this once in Qt. Invoked through `IFilePicker` by `Dashboard.razor` and `StudioLibraryModal.razor`.

`PickRequest`: kind (Folder, OpenFile, SaveFile), title, filter (`Label|*.a;*.b|...`), initial directory, file name, multiselect, default extension.

(Line numbers: `FilePickerHost.razor`.)

- [ ] Modal above everything (z 10050), 640 wide; title or default "Choose a folder" / "Save as" / "Choose a file"; subtitle "Browsing this daemon's own files" (6-15, 163).
- [ ] Quick places: Home, /, up to 12 each under `/mnt`, `/media/$USER`, `/run/media/$USER` (17-21; `DirectoryListing.cs:43-54`).
- [ ] Up button, editable path, Enter or "Go" (23-27). `~` expands; missing path falls back to nearest parent with a message (`DirectoryListing.cs:56-72`).
- [ ] List: folders first, case-insensitive sort, icons, file size; empty text; "first 3000 entries" notice (33-50; `DirectoryListing.cs:13, 33`).
- [ ] Single click: folder navigates (Folder mode: selects); file selects, toggles when multiselect, or fills the name in Save mode (121-131).
- [ ] Double click: enter folder; confirms a single-select open (133-136).
- [ ] Save mode name field (52-54).
- [ ] "Hidden" checkbox (59); filter combo when more than one filter (60-64).
- [ ] Cancel; confirm button "Use this folder" / "Save" / "Add selected" / "Open" (68-69, 165).
- [ ] Validation: "Enter a file name." (no `/`), default extension appended, "Exists - Save again to replace", "Pick a file." (138-159).
- [ ] No backdrop-click or Esc handling today. A newer request cancels the older; closing the window cancels (`RemoteFilePicker.cs:14-32`).
- API: `fs.list {path, patterns, showHidden, dirsOnly}` -> `{path, parent, entries[{name,path,isDir,size}], error, truncated}`, `fs.places`, `fs.exists`. Daemon owns path resolution and filtering. The chosen path is then passed to the specific operation.

## Opening folders and links (host behaviour)

- [ ] "Open folder": local opens the file manager; remote shows a toast "That folder is on the daemon: {path}" and copies the path (`Dashboard.razor:9617-9628`, toast 725-730). Same rule in Qt.
- [ ] Open URL on the UI's machine (`QDesktopServices`); rewrite `localhost`/loopback to the daemon's host (`web/js/gasp-dragdrop.js:184-201`).
- [ ] Copy to clipboard on the UI's machine, same rewrite (211-222).
- **Broken:** "Open Themes Folder" runs `explorer.exe` (`Gasp.Core/Configuration/ThemeService.cs:329-339`).

## Main window (`Gasp.App/Program.cs`)

- [ ] Title `gasp Console - {profile} (:{port})` (50); remote: `gasp Console - {name} (remote)` (`RemoteConsole.cs:126`). Title is set once, not updated on profile change.
- [ ] Icon `app.png` (44-47). Minimum 900x600 (52).
- [ ] Restore size (profile if >= 400x300, else 1440x900) and maximized (41-42, 75-77); position left to the OS. Save on resize/close (79-101). Remote windows: 1440x900, not persisted.
- [ ] Single engine: `gasp.lock` (23). If held, attach to the local daemon, minting an API key named "gasp console (this computer)" if needed (26, `RemoteConsole.cs:100-120`).
  - Rewrite: the UI takes no lock. It needs a local bootstrap: find or start `gaspd`, then authenticate. Today's attach requires `gaspd admin enable`; the new UI needs this to work out of the box (decision: local Unix socket without key, or auto-enable + mint).
- [ ] Closing a local console stops the broadcast and restores muted apps today (`Dashboard.razor:3966-3979`, Dispose). **Changes by contract:** closing the UI never stops a broadcast.
- [ ] CLI: `gasp connect <name|id>`, `gasp connections [list|add|trust|remove]`, `--help`, `--version` (`RemoteConsole.cs:11-97`). `trust` prompts y/N unless a fingerprint is given.
- [ ] Unreachable daemon: error page with name, URL, reason and `gaspd admin status` / `gaspd key list` hints (`RemoteConsole.cs:136-143, 170-173`). Qt: a connection-error view; add auto-reconnect (new).
- [ ] Restart after update relaunches the UI via a helper that waits for the old PID (`AppRestartService.cs:30-84`, `Program.cs:56-60`).

## Tray (`Gasp.App/LinuxTrayService.cs`)

A Python GTK3 / AppIndicator subprocess; silently absent if the bindings are missing. Qt: `QSystemTrayIcon`.

- [ ] Themed icon `gasp` (24-30); fallback `StatusIcon` has tooltip `gasp Console - {profile}` (69-74).
- [ ] Menu: "Show gasp Console", "Quit gasp" (57-65). Fallback icon: left click = show, right click = menu.
- [ ] Show only un-minimizes (`Program.cs:63-67`); it does not raise or un-hide. Quit closes the window (68-72).
- Main local window only; remote windows have no tray.
- Implementing CloseMode (stub today): hide to tray / ask / quit. "Quit" must quit the UI only. Whether tray also offers "Stop broadcast" or on-air state is new scope.

## Control API summary for this file

| Ops | Events |
|---|---|
| `session.info`, `settings.get/set` | `settings.changed` |
| `ai.config.get/set`, `ai.ollama.models` | |
| `tts.status/setAutoDownload/installEngine/downloadVoice/deleteVoice` | `tts.status` |
| `update.state/check/install/defer/restart` | `update.state` |
| `audio.setupVirtualDevices/restoreSpeakers` | |
| `logs.get/clear` | |
| `fs.list/places/exists` | |
| `GET /_gasp/health`, `/_gasp/whoami` (kept) | |

Long operations (installs, downloads) must return immediately and report by event; they outlive the dialog and the UI.
