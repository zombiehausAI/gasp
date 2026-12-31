# Look and behaviour

Paths are relative to `src/`. `CSS` = `Gasp.UI/web/css/gasp-premium.css`, `JS` = `Gasp.UI/web/js/gasp-dragdrop.js`,
`D` = `Gasp.UI/UI/Pages/Dashboard.razor`. From reading the code; nothing was run or screenshotted.
Sizes are CSS px at 100% scale.

## Colour tokens

Base `:root` values (CSS:3-26). With "Sync console with website theme" on (the default, `WebTheme=dark`), a theme overrides most of them (D:161-170), so the **default look is the Dark Studio theme, not these**.

| Token | CSS default | Theme override (`GetConsoleCssVariables`, `Gasp.Core/Configuration/WebThemeDefinition.cs:90-141`) |
|---|---|---|
| bg-main | #121316 | BgDark |
| card-bg / gradient | #191b20 / 180deg #1c1f25 to #16181c | CardBg / 180deg CardBg to bg (light: flat) |
| card-border / hover | #262931 / #363b46 | CardBorder / CardBorderHover |
| text-main / muted / sub | #fff / #8e95a5 / #5f6675 | TextBright / TextMuted / TextDim |
| pill-bg / border | #22252c / #2f343e | InputBg / CardBorder (light #f1f5f9 / #cbd5e1) |
| input-bg / border | n/a | InputBg / CardBorder |
| accent-blue, accent-color | #00d2ff | **profile `AccentColor`** (default #ef4444), else theme accent |
| accent-glow | n/a | AccentGlow |
| topbar-bg / border | #141519 / #20232a | HeaderBg / HeaderBorder |
| panel-bg / border, panel-sub-bg / border | n/a | #12141a / #232731, #1a1d26 / #2d323e (light variants) |
| meter-box bg / border | #0f1013 / #22252c | same dark; light #f8fafc / #e2e8f0 |
| vu-needle | #fff | light #0f172a |
| talk-btn bg/border/text/shadow | see Meters | light variants |
| card-shadow | 0 4 20 rgba(0,0,0,.45) | light: 0 1 3 rgba(0,0,0,.05) |

Fixed (never themed): on-air red #ff3344, on-air bg #291013, on-air glow 0 0 24 rgba(255,51,68,.55), meter green/yellow/red #22c55e/#eab308/#ef4444, primary button #ff3344 (hover #ff4757).

Because the profile accent is always passed (D:164), the default accent is **red** although Dark Studio declares cyan. Picking a theme also copies its accent into the profile (D:2992-2999).

Many colours are hardcoded inline and ignore themes. Most frequent in D + settings + picker: #00d2ff (180), #64748b (143), #94a3b8 (136), #ef4444 (84), #10b981 (78), #cbd5e1 (62), #232731 (56), #38bdf8 (51), #f59e0b (49), #c084fc (23, AI/plugins purple), #12141a, #14171e, #161922, #282f3e. In Qt give these semantic tokens (info cyan, muted, success, warn, danger, ai, panel, panel border), initialised to the current literals so dark themes look the same.

## Fonts

- [ ] `Inter, -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif` (CSS:31). Inter is not bundled, so the face depends on the machine. Decide whether to bundle it.
- [ ] Mono: `monospace` (dB, widths, logs); `JetBrains Mono` for mount tags (D:110).
- [ ] Sizes are dense. In use: 11 and 10 dominate, then 9, 12, 14, 13 (8 to 22 overall). Card title 15/600, letter-spacing -0.2. Label 12/500 muted. ON AIR 14/700, spacing 1.5. Weights 500-800.
- [ ] Icons are inline SVG (stroke 2) and emoji. Emoji need a colour emoji font; bundle SVGs if identical rendering matters.

## Radii and spacing

- Cards 16 (12 narrow); modal 14 (10 narrow); meter boxes 12; inputs, buttons 10; soundboard, mic option 8; small boxes 4/6/8 (the common inline radii); pills 20-24.
- Card padding 20; header bottom margin 16; column and grid gap 18; grid padding 18/24/32/24.
- Controls: select/input 10x14 pad, 13px; primary 10x18; secondary 9x16; pill 6x16, 12/600. Scrollbar 6px, radius 3 (CSS:39-53).
- Focus: accent border + 2px rgba(0,210,255,.15) ring, hardcoded cyan (CSS:453-456).

## Themes (`Gasp.Core/Configuration/ThemeService.cs`)

- [ ] Built in (33-253): dark, goth, pink, flowers, light, rock, synthwave, cyberpunk, space, lofi, ocean. Copy the hex values from there.
- [ ] Custom: `~/.gasp/themes/*.json`, needs `id` and `name` (291-316). Fields: `id, name, icon, description, accentColor, bgDark, cardBg, cardBorder, cardBorderHover, headerBg, headerBorder, inputBg, textBright, textMuted, textDim, accentGlow, amberColor, playCream, cssVariables` (`WebThemeDefinition.cs:6-65`).
- [ ] `cssVariables` overrides any token, verbatim CSS (137-139). Values may be gradients or shadow strings. Qt cannot apply arbitrary CSS: support colours, plus a parser for `linear-gradient` and shadows on known tokens; ignore the rest. Behaviour change to flag.
- [ ] Refresh and Open Folder buttons; theme pills `icon name (User)`; "Sync console" checkbox (D:5752-5776). Off means base `:root` values.
- [ ] Accent: colour well + Red/Cyan/Purple/Green/Amber presets (D:5798-5812).
- [ ] Light = id `light` or bgDark starting `#e`/`#f` (`WebThemeDefinition.cs:87-88`). It adds a large override sheet (D:172-716) that rewrites hardcoded dark boxes by matching inline style strings. In Qt this falls out of tokens; use D:172-716 as the light palette reference (panels #f8fafc, border #e2e8f0, pills #fff/#cbd5e1, active #0284c7, text #0f172a/#475569).
- **Broken:** the generated `example-synthwave.json` reuses id `synthwave` (ThemeService.cs:261-286), and lookup returns the first match (324-326), so the user file is never applied.
- **Stub:** "Dynamic Ambient Backdrop" checkbox saves `EnableDynamicBackdrop` (D:3009-3014); I found no code that renders it.
- The web player uses the same theme files; the daemon keeps theme loading and serves definitions. API: `themes.list`, `themes.refresh`, `ev: themes.changed`.

## Page structure

Top to bottom: update banner, (toast), top bar, station switcher bar, optional card/layout panel, column grid (D:722-1463).

- [ ] Top bar (CSS:56-69): sticky, 12x24, wraps. Left: hamburger 38x38, "Gasp Console", Add/Manage Cards, Columns, Plugins, profile selector. Centre: ON AIR badge + TX meter. Right: web player, share, listeners, indexing pill, Library, Settings.
- [ ] Station bar (D:53-158): 6x16; pills radius 8, live dot 8px pulsing, mount tag, ON AIR/OFF button, dashed "add".
- [ ] Grid max width 1700 centred (CSS:155-163); >=1800 viewport: 1920, gap 22, padding 22/32/40 (166-172); 4+ columns: full width (D:2799).

## Card anatomy

- [ ] Gradient fill, 1px border (hover colour on hover), radius 16, padding 20, drop shadow (CSS:317-330).
- [ ] Header (whole header is the drag handle, grab/grabbing cursor, CSS:332-342): icon + title (+ optional badge) | collapse `−`/`+` (title says Expand/Collapse) | remove `✕` (e.g. D:5117-5120, 3986-4005).
- [ ] Body: free content. Common parts: pill groups, label + select/slider, inset panels, lists with own scroll (max heights 90-480, e.g. D:5338, 6413).
- [ ] Buttons: dots/collapse are transparent with hover fill (CSS:355-392); primary has red glow and lifts 1px; secondary gets accent border on hover (840-875).

## Column layout

- [ ] 2 to 6 columns by preset (D:1299-1330); `✕` on a column header when more than 2, cards move to the left neighbour (D:2861-2876).
- [ ] 3-column proportions (D:2802-2810): Studio `310|1fr|340`, Equal `1:1:1`, WideLeft `420|1fr|310`, WideRight `310|1fr|440`, CenterStage `260|1fr|280`, Custom `L|1fr|R`.
- [ ] Custom sliders L and R, 200-550 step 10, live (D:1364-1393).
- [ ] 2 columns `1fr 1fr`; 4+ `repeat(n, minmax(280px, 1fr))` (D:2814-2818). Below n*280 the page overflows and `body` hides horizontal overflow (CSS:36).
- [ ] Column header: 10px uppercase name, card count, pencil; click to edit inline, Enter/Escape/blur ends (D:1420-1450). Escape does not revert a committed change.
- [ ] Default names: 2 = Left Deck/Right Deck; 3 = Left Column/Center Stage/Right Console; else Column N (D:2900-2915).
- [ ] "+ Add Card" dashed button ends every column (D:1461).
- [ ] Column min height 400, so empty columns accept drops (CSS:309-314).
- [ ] Responsive: <=1440 compact top bar; **<=1200 grid forced to 2 columns regardless of setting** (CSS:201-220; further columns wrap to a new row); <=800 one column (223-279); <=520 (281-307). The window minimum is 900 wide, so the desktop app reaches the first two only. Keep the 2-column fallback.
- Persistence (D:2150-2161, 2934-2966): `ColumnCount, ColumnLayoutMode, CustomLeftWidth, CustomRightWidth, ColumnNames, MultiColumnCards, Left/Center/RightColumnCards, CollapsedCards`. Keep writing all of them for 1.x compatibility. API: `layout.get/set`, `ev: layout.changed` (multiple UIs can be connected).
- Default layout (D:2121-2140): [audio-routing, dj-eq, network-access, web-branding] [vu-talk, voice-fx, queue, chat] [encoding, media-player, soundboard].

## Drag and drop, collapse, resize

SortableJS 1.15.2 configured in JS:27-63.

- [ ] Drag from the header only. Never from buttons, selects, inputs, text areas, links, `.gasp-no-drag`, dots buttons, pills (40-41).
- [ ] 3px threshold (39); within and between all columns (28).
- [ ] Live reorder: neighbours animate 250ms, cubic-bezier(.2,1,.3,1) as the drag passes; swap threshold .65 (29-30, 42).
- [ ] Drop placeholder: card at .35 opacity, rgba(255,51,68,.06) fill, 2px dashed rgba(255,51,68,.5), radius 16 (CSS:410-415).
- [ ] Lifted card follows the pointer: opacity .95, scale 1.02, shadow 0 16 40 rgba(0,0,0,.7) + 0 0 20 rgba(255,51,68,.25) (CSS:417-425; JS:36-39).
- [ ] On drop, save layout (D:2070-2085). Adding a card goes to the column with fewest cards (D:2108-2117).
- [ ] Autoscroll near edges: SortableJS default, not configured here; implement it in Qt.
- [ ] Collapse: hides everything but the header, padding 10x18, no header margin (CSS:394-408); persisted per card id (D:1476-1488).
- [ ] No card resizing exists. The only resizing is column presets and the custom sliders; card height follows content; the page scrolls as a whole.

## UI scaling

- [ ] 80-200% (step 5), live, CSS `zoom` on `:root` (D:48-51). Scales everything, dialogs included, and reduces the effective layout width.
- Qt: scale the whole scene at runtime (below). `QT_SCALE_FACTOR` alone needs a restart, so it is not parity.

## Meters

Levels are pushed every 50 ms (D:1928-1947; `JS:102-175`). Inputs: mixer L/R, mic level (linear 0-1), live flag. **Daemon:** send a `meters` event at about 20 Hz `{l, r, mic, live}`; UI does the mapping and animation. The same timer feeds dead-air detection and peak listener count (D:1937-1940), which must move to the daemon.

- [ ] VU dials (D:5124-5165, CSS:459-537): two 130x85 dials in a box 100 high. Arc path radius 55: track #2a2e38 width 4; green, yellow, red segments dashed 3/1; labels -20, -8, 0, +3, "VU". Labels L / Stereo / R.
  - Needle 2x68 with glow, pivot at 50% 95%, hub 12px. Angle `-45 + min(1,v)^0.52 * 85` degrees; `v <= 0.002` = -45 (JS:77-99). Transition 80ms cubic-bezier(.1,.9,.2,1).
  - `initVuMeters` sets -38 until the first level (JS:70-75).
- [ ] Stream out bars L/R (CSS:1032-1082; D:5230-5263): 10px track #0d0f12, fill gradient green to 65%, yellow 82%, red 100%; width `v^0.65*100%`; 50ms linear. Note the gradient spans the fill, not the track.
  - dB text: `20log10(v)` 1 decimal; "-60 dB" floor; "-inf dB" at v<=0.0005. Tick labels -40 -24 -12 -6 -3 0 are evenly spaced and do not match the bar curve.
- [ ] Mic bar: same, gradient #00d2ff, #38bdf8, #818cf8 (D:5267-5273).
- [ ] TX badge states (CSS:886-936; JS:149-163): "TRANSMITTING TO STREAM" green (live and L or R > .005), "STREAM READY (SILENCE)" yellow, "OFF-AIR (PREVIEW MONITOR)" grey. **Broken:** the active dot animation names `Gasp-pulse`, which is not defined (CSS:927).
- [ ] Top bar TX: 52x6 bar, green/yellow(70%)/red; width = mean of the two percentages, minimum 8% when live, 0 off (JS:165-174; CSS:939-1030).
- [ ] TALK button 120px circle, radial gradient at 35% 35% (#353a43, #1c1e23 60%, #131518), 4px #2d323b border; hover scale 1.02; pressed/active scale .97, red gradient and glow (CSS:548-580).

## Animations

- [ ] ON AIR dot: 2s scale .9-1.2, opacity .8-1 (CSS:116-135); off: grey #555c6b, still.
- [ ] TX dot 1.6s ease-in-out (CSS:982-1031). Station live dot 2s, opacity 1-.7 (D:92-97, 155-158).
- [ ] Modal: backdrop rgba(0,0,0,.78) + 6px blur, fade 150ms; panel scale .96 + 6px rise, 180ms cubic-bezier(.16,1,.3,1) (CSS:1127-1175). Max height 88vh; compact when <=768 wide or <=700 high (1177-1187).
- [ ] Hover transitions 150-250ms; theme change fades 250ms (CSS:36, 68).
- [ ] Media progress fill 150ms linear (CSS:735-742). Play button 42px white circle, hover scale 1.08 (785-804). Soundboard 3-column grid, active red (806-838).

## Behaviour that is timer driven today (D:1892-1925)

1s: refresh application list, extrapolate track position, read `~/.gasp/obs/lyrics.txt`, restart the HTTP server if down, repaint. All but the repaint belong in the daemon; publish state as events.

## Broken styling seen (decide the intended look)

- `.gasp-switch` / `.gasp-slider` have no base CSS, only light-theme colours (D:694-699). Dark theme likely shows raw checkboxes (e.g. D:5887). Qt: draw a real switch.
- `.gasp-btn`, `.gasp-btn-danger` are used (D:784, 6921, 7032) but not defined. Qt: red-tinted outline button as styled inline at D:784.
- `.form-range`, `.spinner-border` are Bootstrap classes; Bootstrap is not loaded.

## Recommendation: Qt Quick (QML), C++ models

Use Qt Quick with fully custom controls on `QtQuick.Controls.Basic`, `QApplication` (for `QSystemTrayIcon`), Qt 6.5+.

Why, for this UI:

1. The look is custom everywhere: gradients, radial gradients, glows, translucent borders, pills, needles. QML does these declaratively (`Rectangle`, `Shape`, `MultiEffect`). Widgets would need QSS (no shadows, transitions or transforms) plus a lot of custom `paintEvent`.
2. Card drag with live reflow, lift scale and 250ms neighbour animation is transitions and `DragHandler`. In Widgets it means hand-built placeholder logic and animating against layouts.
3. Runtime 80-200% zoom: size a root item to `window / zoom` and set `scale: zoom` (overlay/popups too). Widgets would need every font, margin and QSS rebuilt.
4. Live theming: a `Theme` singleton with bound properties repaints everything, including JSON custom themes.
5. 20 Hz needles and meters plus blur are GPU scene graph work.

Costs and risks:

- Library tables are where Widgets is stronger. Use `QAbstractListModel`/`QAbstractTableModel` with `ListView`/`TableView` (virtualised delegates); prototype the library with 100k rows early.
- Cards are variable height: use one `Flickable` page with a positioner per column and `Repeater` (all cards instantiated, about 38 types). Load card bodies with `Loader` so hidden or collapsed cards cost little.
- Custom drag-and-drop between columns is not built in; budget for it (threshold, placeholder, autoscroll, no-drag zones).
- Controls (combo popup, colour picker, tooltips, text fields, scrollbars) need styling once.
- `scale` transform can soften text at fractional factors; test early. Fallback is a `Theme.s` size multiplier.
- Needs a working GL/Vulkan stack; the software backend drops effects.

Widgets would be preferable only if native desktop appearance mattered more than matching the current look.
