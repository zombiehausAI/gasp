import QtQuick

// The format and bitrate of a stream, from the list the daemon's FFmpeg can produce.
Column {
    id: root
    required property var client
    required property string format
    required property var bitrate
    signal formatPicked(string id)
    signal bitrateEdited(int kbps)
    readonly property var choices: client.state.formats || []
    readonly property var chosen: choices.find(f => f.id === format)
    spacing: 6
    width: parent ? parent.width : 0

    Text { text: "Format"; color: Theme.muted; font.pixelSize: 12 }
    GCombo {
        objectName: "format"
        width: parent.width
        model: root.choices
        currentIndex: root.choices.findIndex(f => f.id === root.format)
        onActivated: root.formatPicked(currentValue)
    }
    Text {
        objectName: "bitrateLabel"
        text: !root.chosen ? "Bitrate (kbit/s)"
              : root.chosen.max ? "Bitrate (kbit/s, " + root.chosen.min + " to " + root.chosen.max + ")"
              : "No bitrate to set for this format"
        color: Theme.muted
        font.pixelSize: 12
    }
    GField {
        objectName: "bitrate"
        visible: !root.chosen || root.chosen.max > 0
        width: parent.width
        text: root.bitrate
        onTextEdited: root.bitrateEdited(Number(text))
    }
}
