pragma Singleton
import QtQuick

// The 1.x "Dark Studio" theme. The accent comes from the profile, as it does there.
QtObject {
    property color accent: "#ef4444"
    property var palette: ({}) // the daemon's theme; each colour falls back to Dark Studio
    readonly property bool light: /^#[ef]/i.test(palette.bgDark || "")
    readonly property color panel: light ? "#f8fafc" : "#0f1013"
    readonly property color panelBorder: light ? "#e2e8f0" : "#22252c"
    readonly property color sunken: light ? "#f8fafc" : "#0d0f12"
    readonly property color hover: light ? "#e2e8f0" : "#20232b"
    readonly property color selected: light ? "#ffffff" : "#1a1d26"
    readonly property color needle: light ? "#0f172a" : "#ffffff"
    readonly property color bg: palette.bgDark || "#0d0f12"
    readonly property color card: palette.cardBg || "#16181d"
    readonly property color cardBorder: palette.cardBorder || "#232730"
    readonly property color cardBorderHover: palette.cardBorderHover || "#313744"
    readonly property color header: palette.headerBg || "#101216"
    readonly property color headerBorder: palette.headerBorder || "#1c1f26"
    readonly property color input: palette.inputBg || "#101216"
    readonly property color pill: palette.inputBg || "#101216"
    readonly property color text: palette.textBright || "#ffffff"
    readonly property color muted: palette.textMuted || "#8c93a4"
    readonly property color dim: palette.textDim || "#5c6374"
    readonly property color onAir: "#ff3344"
    readonly property color onAirBg: "#291013"
    readonly property color green: "#22c55e"
    readonly property color yellow: "#eab308"
    readonly property color red: "#ef4444"
}
