pragma Singleton
import QtQuick

// The 1.x "Dark Studio" theme. The accent comes from the profile, as it does there.
QtObject {
    property color accent: "#ef4444"
    property var palette: ({}) // the daemon's theme; each colour falls back to Dark Studio
    property var art: ({}) // {tint, accent} of the cover on air, when dynamic theming is on
    // A theme colour with some of the cover's mixed in.
    function tinted(base, amount) {
        if (!art.tint)
            return base
        const tint = Qt.color(art.tint)
        return Qt.tint(base, Qt.rgba(tint.r, tint.g, tint.b, amount))
    }
    readonly property bool light: /^#[ef]/i.test(palette.bgDark || "")
    readonly property color panel: light ? "#f8fafc" : "#0f1013"
    readonly property color panelBorder: light ? "#e2e8f0" : "#22252c"
    readonly property color sunken: light ? "#f8fafc" : "#0d0f12"
    readonly property color hover: light ? "#e2e8f0" : "#20232b"
    readonly property color selected: light ? "#ffffff" : "#1a1d26"
    readonly property color needle: light ? "#0f172a" : "#ffffff"
    readonly property color bg: tinted(palette.bgDark || "#0d0f12", 0.22)
    readonly property color card: tinted(palette.cardBg || "#16181d", 0.16)
    readonly property color cardBorder: tinted(palette.cardBorder || "#232730", 0.4)
    readonly property color cardBorderHover: tinted(palette.cardBorderHover || "#313744", 0.4)
    readonly property color header: tinted(palette.headerBg || "#101216", 0.2)
    readonly property color headerBorder: tinted(palette.headerBorder || "#1c1f26", 0.4)
    readonly property color input: tinted(palette.inputBg || "#101216", 0.12)
    readonly property color pill: tinted(palette.inputBg || "#101216", 0.12)
    readonly property color text: palette.textBright || "#ffffff"
    readonly property color muted: palette.textMuted || "#8c93a4"
    readonly property color dim: palette.textDim || "#5c6374"
    readonly property color onAir: "#ff3344"
    readonly property color onAirBg: "#291013"
    readonly property color green: "#22c55e"
    readonly property color yellow: "#eab308"
    readonly property color red: "#ef4444"
}
