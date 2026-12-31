import QtQuick

// Who is connected to the selected station's stream.
Column {
    id: root
    required property var client
    property var info: ({})
    spacing: 6
    width: parent ? parent.width : 0

    function refresh() { client.call("GET", "/v1/listeners", {}, {}, r => info = r) }
    function size(bytes) { return (bytes / 1048576).toFixed(1) + " MB" }
    function time(s) { return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0") }

    Component.onCompleted: refresh()
    Timer { running: root.visible && root.client.connected; interval: 2000; repeat: true; onTriggered: root.refresh() }

    Text {
        text: (root.info.count || 0) + " listening now · peak " + (root.info.peak || 0) + " · "
              + (root.info.format || "") + " " + (root.info.bitrate || "") + "k"
        color: Theme.muted
        font.pixelSize: 12
    }
    Text {
        visible: !root.info.count
        text: "Nobody is connected"
        color: Theme.dim
        font.pixelSize: 11
    }
    ListView {
        width: parent.width
        height: Math.min(contentHeight, 260)
        clip: true
        model: root.info.listeners || []
        delegate: Item {
            id: row
            required property var modelData
            width: ListView.view.width
            height: 28
            PlainText {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - 180
                elide: Text.ElideMiddle
                text: row.modelData.address
            }
            Text {
                anchors { right: kick.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                text: root.time(row.modelData.seconds) + " · " + root.size(row.modelData.bytes)
                color: Theme.muted
                font.pixelSize: 11
            }
            GButton {
                id: kick
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                text: "Kick"
                onClicked: root.client.call("POST", "/v1/listeners", {}, { kick: row.modelData.id }, r => root.info = r)
            }
        }
    }
}
