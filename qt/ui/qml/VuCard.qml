import QtQuick

// Meters only: the microphone and talk controls arrive with the daemon's microphone support.
Column {
    id: root
    required property var client
    spacing: 10
    width: parent ? parent.width : 0

    Rectangle {
        width: parent.width
        height: 116
        radius: 12
        color: "#0f1013"
        border.color: "#22252c"
        Row {
            anchors.centerIn: parent
            spacing: Math.max(0, (parent.width - 240) / 3)
            VuDial { label: "L"; level: root.client.levelLeft }
            VuDial { label: "R"; level: root.client.levelRight }
        }
    }
    Text {
        readonly property bool live: root.client.state.live === true
        readonly property bool audio: Math.max(root.client.levelLeft, root.client.levelRight) > 0.005
        text: live ? (audio ? "● TRANSMITTING TO STREAM" : "● STREAM READY (SILENCE)") : "● OFF-AIR (PREVIEW MONITOR)"
        color: live ? (audio ? Theme.green : Theme.yellow) : Theme.dim
        font.pixelSize: 10
        font.weight: Font.Bold
    }
    StreamBar { width: parent.width; label: "L"; level: root.client.levelLeft }
    StreamBar { width: parent.width; label: "R"; level: root.client.levelRight }
}
