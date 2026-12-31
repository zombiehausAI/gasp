import QtQuick
import QtQuick.Controls.Basic

// The private preview, shown while one is running. It plays on the daemon's machine only.
Column {
    id: strip
    required property var client
    readonly property var info: client.audition
    visible: info.active === true
    spacing: 2

    function send(body) { client.call("POST", "/v1/audition", {}, body) }

    Item {
        width: parent.width
        height: 30
        PlainText {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - buttons.width - 8
            elide: Text.ElideRight
            text: "🎧 " + (strip.info.title || "")
            color: Theme.yellow
            font.pixelSize: 12
        }
        Row {
            id: buttons
            anchors.right: parent.right
            GButton { flat_: true; text: strip.info.playing ? "⏸" : "▶"; onClicked: strip.send({ action: strip.info.playing ? "pause" : "play" }) }
            GButton { objectName: "stopAudition"; flat_: true; text: "✕"; onClicked: strip.send({ action: "stop" }) }
        }
    }
    Slider {
        id: seek
        width: parent.width
        to: Math.max(1, strip.info.duration || 1)
        onPressedChanged: if (!pressed) strip.send({ action: "seek", position: Math.round(value) })
        Binding on value { when: !seek.pressed; value: strip.info.position || 0; restoreMode: Binding.RestoreNone }
    }
    Text {
        visible: strip.info.onAir === true
        width: parent.width
        wrapMode: Text.WordWrap
        text: "⚠ A live station captures all system audio, so listeners hear this preview too."
        color: Theme.yellow
        font.pixelSize: 11
    }
}
