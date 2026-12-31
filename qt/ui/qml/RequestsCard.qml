import QtQuick
import QtQuick.Controls.Basic

// Songs listeners have asked for, in the order the host wants them.
Column {
    id: root
    required property var client
    readonly property var info: client.requests
    readonly property var items: info.items || []
    spacing: 8
    width: parent ? parent.width : 0

    function send(action, id) {
        client.call("POST", "/v1/requests", {}, { station: info.station, action: action, id: id || "" })
    }

    Row {
        spacing: 6
        GButton {
            primary: root.info.enabled === true
            text: root.info.enabled ? "ON" : "OFF"
            onClicked: root.client.updateStation(root.info.station, { EnableSongRequests: !root.info.enabled })
        }
        GButton { text: "Clear All"; enabled: root.items.length > 0; onClicked: root.send("clear") }
        PlainText { anchors.verticalCenter: parent.verticalCenter; text: root.items.length + " waiting"; color: Theme.muted }
    }
    PlainText {
        visible: root.info.enabled === false
        text: "Listeners cannot send requests while this is off"
        color: Theme.yellow
        font.pixelSize: 11
    }
    PlainText { visible: root.items.length === 0; text: "No requests yet"; color: Theme.dim }

    ListView {
        width: parent.width
        height: Math.min(contentHeight, 320)
        clip: true
        spacing: 8
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        model: root.items
        delegate: Column {
            id: request
            required property var modelData
            required property int index
            width: ListView.view.width - 10
            spacing: 2
            PlainText {
                width: parent.width
                wrapMode: Text.Wrap
                font.weight: Font.DemiBold
                text: (request.index + 1) + ". " + request.modelData.query
            }
            PlainText {
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
                color: Theme.muted
                text: request.modelData.dedication ? "For " + request.modelData.dedication : ""
            }
            Item {
                width: parent.width
                height: 28
                PlainText {
                    anchors.verticalCenter: parent.verticalCenter
                    color: request.modelData.status === "Accepted" ? Theme.green
                         : request.modelData.status === "Declined" ? Theme.red : Theme.dim
                    text: request.modelData.status + " · " + Qt.formatTime(new Date(request.modelData.requestedAt), "h:mm AP")
                }
                Row {
                    anchors.right: parent.right
                    GButton { flat_: true; text: "▲"; onClicked: root.send("up", request.modelData.id) }
                    GButton { flat_: true; text: "▼"; onClicked: root.send("down", request.modelData.id) }
                    GButton { flat_: true; text: "✓"; onClicked: root.send("accept", request.modelData.id) }
                    GButton { flat_: true; text: "✗"; onClicked: root.send("decline", request.modelData.id) }
                    GButton { flat_: true; text: "🗑"; onClicked: root.send("remove", request.modelData.id) }
                }
            }
        }
    }
}
