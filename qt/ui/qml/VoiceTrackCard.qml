import QtQuick

// Record a link off air, hear it back, and queue it as the next song.
Column {
    id: root
    required property var client
    property var info: ({})
    spacing: 6
    width: parent ? parent.width : 0

    function refresh() { client.call("GET", "/v1/voicetracks", {}, {}, r => info = r) }
    function send(body) { client.call("POST", "/v1/voicetracks", {}, body, r => info = r) }
    Component.onCompleted: refresh()
    Timer {
        running: root.visible && root.client.connected
        interval: root.info.recording ? 500 : 5000
        repeat: true
        onTriggered: root.refresh()
    }

    GButton {
        objectName: "record"
        primary: root.info.recording === true
        text: root.info.recording ? "■ Stop (" + root.info.seconds + " s)" : "● Record"
        onClicked: root.send({ record: !root.info.recording })
    }
    ListView {
        width: parent.width
        height: Math.min(contentHeight, 200)
        clip: true
        model: root.info.recordings || []
        delegate: Column {
            id: row
            required property var modelData
            width: ListView.view.width
            spacing: 3
            PlainText { width: parent.width; elide: Text.ElideMiddle; text: row.modelData.name + " · " + row.modelData.seconds + " s" }
            Row {
                spacing: 6
                GButton {
                    text: "🎧"
                    onClicked: root.client.call("POST", "/v1/audition", {}, { action: "start", recording: row.modelData.name })
                }
                GButton { text: "Play next"; onClicked: root.send({ commit: row.modelData.name }) }
                GButton { text: "✕"; onClicked: root.send({ remove: row.modelData.name }) }
            }
        }
    }
}
