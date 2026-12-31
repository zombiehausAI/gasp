import QtQuick

// The microphone's voice.
Column {
    id: root
    required property var client
    readonly property var mic: client.mic
    spacing: 8
    width: parent ? parent.width : 0

    function send(body) { client.call("POST", "/v1/mic", {}, body) }

    Text {
        text: root.mic.live ? "● Line open" : "Line closed"
        color: root.mic.live ? Theme.accent : Theme.muted
        font.pixelSize: 12
        font.weight: Font.Bold
    }
    GButton {
        objectName: "line"
        primary: root.mic.live === true
        text: root.mic.live ? "Disconnect" : "Connect"
        onClicked: root.send({ action: "tap" })
    }
    Text { text: "Voice"; color: Theme.muted; font.pixelSize: 11 }
    GCombo {
        objectName: "voice"
        width: parent.width
        model: root.mic.effects || []
        currentIndex: model.findIndex(e => e.id === root.mic.effect)
        onActivated: root.send({ effect: currentValue })
    }
    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: "Your own effect chains go in voice_effects in the daemon's data folder."
        color: Theme.dim
        font.pixelSize: 10
    }
}
