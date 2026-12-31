import QtQuick

// Master meters and the talk controls.
Column {
    id: root
    required property var client
    spacing: 10
    width: parent ? parent.width : 0

    Rectangle {
        width: parent.width
        height: 116
        radius: 12
        color: Theme.panel
        border.color: Theme.panelBorder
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
    StreamBar { width: parent.width; label: "Mic"; level: root.client.micLevel }

    readonly property var mic: client.mic
    readonly property bool muteMode: mic.mode === "PushToMute"
    function send(body) { client.call("POST", "/v1/mic", {}, body) }

    Row {
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: 6
        GButton { text: "Push to Talk"; primary: !root.muteMode; onClicked: root.send({ mode: "PushToTalk" }) }
        GButton { text: "Push to Mute"; primary: root.muteMode; onClicked: root.send({ mode: "PushToMute" }) }
    }
    // Tap latches (or mutes) until tapped again; holding lasts as long as the hold.
    Rectangle {
        id: talk
        objectName: "talk"
        anchors.horizontalCenter: parent.horizontalCenter
        width: 104
        height: 104
        radius: 52
        color: root.mic.live ? Theme.onAir : Theme.pill
        border.width: 3
        border.color: root.mic.live ? "#ff8a93" : area.containsMouse ? Theme.accent : Theme.cardBorderHover
        Text {
            anchors.centerIn: parent
            text: root.mic.live ? "LIVE" : root.muteMode ? "MUTED" : "TALK"
            color: Theme.text
            font.pixelSize: 16
            font.weight: Font.Bold
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            enabled: root.client.connected
            preventStealing: true
            property double since: 0
            function released_(tapped) {
                if (since === 0)
                    return
                const quick = tapped && Date.now() - since < 300
                since = 0
                root.send({ action: quick ? "tap" : "up" })
            }
            onPressed: { since = Date.now(); root.send({ action: "down" }) }
            onReleased: released_(true)
            onCanceled: released_(false)
        }
        // The daemon drops a hold that stops being repeated.
        Timer { interval: 600; repeat: true; running: area.pressed; onTriggered: root.send({ action: "down" }) }
    }
    Text {
        width: parent.width
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: root.mic.problem || (root.muteMode ? "Tap to mute or unmute, or hold to mute" : "Tap to latch, or hold to talk")
        color: root.mic.problem ? Theme.yellow : Theme.dim
        font.pixelSize: 11
    }
    GButton {
        anchors.horizontalCenter: parent.horizontalCenter
        text: root.mic.monitor ? "🎧 Hear Myself on" : "🎧 Hear Myself off"
        onClicked: root.send({ monitor: !root.mic.monitor })
    }
}
