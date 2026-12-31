import QtQuick
import QtQuick.Controls.Basic

// Other stations' streams mixed into ours.
Column {
    id: root
    required property var client
    property var info: ({})
    spacing: 8
    width: parent ? parent.width : 0

    function refresh() { client.call("GET", "/v1/relays", {}, {}, r => info = r) }
    function send(body, done) {
        client.call("POST", "/v1/relays", {}, body, r => { info = r; if (done) done() })
    }

    Component.onCompleted: refresh()
    Timer { running: root.visible && root.client.connected; interval: 1500; repeat: true; onTriggered: root.refresh() }

    GButton {
        objectName: "handOff"
        primary: root.info.handOff === true
        text: root.info.handOff ? "Take back" : "Hand off to guests"
        onClicked: root.send({ handOff: !root.info.handOff })
    }
    Repeater {
        // By count, so that a slider being dragged survives a refresh.
        model: (root.info.relays || []).length
        delegate: Column {
            id: row
            required property int index
            readonly property var relay: (root.info.relays || [])[index] || ({})
            width: root.width
            spacing: 4
            PlainText { width: parent.width; elide: Text.ElideRight; text: row.relay.Name || ""; font.weight: Font.Bold }
            PlainText {
                width: parent.width
                elide: Text.ElideMiddle
                color: Theme.dim
                font.pixelSize: 10
                text: row.relay.StreamUrl || ""
            }
            PlainText {
                width: parent.width
                elide: Text.ElideRight
                color: row.relay.connected ? Theme.text : Theme.muted
                font.pixelSize: 11
                text: row.relay.title ? row.relay.artist + " - " + row.relay.title : row.relay.status || ""
            }
            Row {
                spacing: 6
                GButton {
                    primary: row.relay.IsEnabled === true
                    text: row.relay.IsEnabled ? "Disconnect" : "Connect"
                    onClicked: root.send({ connect: row.relay.Id, on: !row.relay.IsEnabled })
                }
                GButton {
                    primary: row.relay.cue === true
                    enabled: row.relay.connected === true
                    text: "🎧 Cue"
                    onClicked: root.send({ cue: row.relay.Id, on: !row.relay.cue })
                }
                GButton {
                    primary: row.relay.IsMuted === true
                    text: "Mute"
                    onClicked: root.send({ set: row.relay.Id, IsMuted: !row.relay.IsMuted })
                }
                GButton { text: "✕"; onClicked: root.send({ remove: row.relay.Id }) }
            }
            ParamSlider {
                label: "Volume"
                unit: "x"
                from: 0
                to: 1.5
                step: 0.05
                decimals: 2
                value: row.relay.Volume ?? 1
                onEdited: v => root.send({ set: row.relay.Id, Volume: v })
            }
            ParamSlider {
                label: "Fade in"
                unit: " s"
                from: 0
                to: 10
                step: 1
                decimals: 0
                value: row.relay.FadeInSeconds ?? 3
                onEdited: v => root.send({ set: row.relay.Id, FadeInSeconds: v })
            }
        }
    }
    GField { id: url; objectName: "relayUrl"; width: parent.width; placeholderText: "http://their-server:8000/stream" }
    GField { id: name; width: parent.width; placeholderText: "Name (optional)"; maximumLength: 100 }
    GButton {
        objectName: "addRelay"
        primary: true
        text: "Add relay"
        enabled: url.text.trim() !== ""
        onClicked: root.send({ add: { StreamUrl: url.text, Name: name.text } }, () => { url.clear(); name.clear() })
    }
}
