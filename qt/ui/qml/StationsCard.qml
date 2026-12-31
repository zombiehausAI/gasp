import QtQuick

// Every station, at a glance.
Column {
    id: root
    required property var client
    readonly property var stations: client.state.stations || []
    property var info: ({})
    spacing: 8
    width: parent ? parent.width : 0

    function address(mount) {
        const base = info.internet || info.lan || info.local || ""
        return base + "/" + mount
    }
    function refresh() { client.call("GET", "/v1/network", {}, {}, r => info = r) }
    Component.onCompleted: refresh()
    Timer { running: root.visible && root.client.connected; interval: 5000; repeat: true; onTriggered: root.refresh() }

    Text { text: root.stations.length + " channels"; color: Theme.muted; font.pixelSize: 12 }
    ListView {
        width: parent.width
        height: Math.min(contentHeight, 320)
        clip: true
        spacing: 8
        model: root.stations.length
        delegate: Column {
            id: row
            required property int index
            readonly property var station: root.stations[index] || ({})
            width: ListView.view.width
            spacing: 3
            PlainText {
                width: parent.width
                elide: Text.ElideRight
                text: (row.station.live ? "● " : "○ ") + (row.station.primary ? "★ " : "") + (row.station.name || "")
                      + "  /" + (row.station.mount || "")
                font.weight: Font.Bold
            }
            PlainText {
                width: parent.width
                elide: Text.ElideMiddle
                color: Theme.dim
                font.pixelSize: 10
                text: root.address(row.station.mount)
            }
            Row {
                spacing: 6
                GButton { text: "Select"; onClicked: root.client.stationAction(row.station.id, "select") }
                GButton {
                    primary: row.station.live === true
                    text: row.station.live ? "On air" : "Go live"
                    onClicked: root.client.stationAction(row.station.id, row.station.live ? "stop" : "start")
                }
                GButton { text: "Copy"; onClicked: clipboard.put(root.address(row.station.mount)) }
                GButton {
                    visible: !row.station.primary
                    text: "★ Make main"
                    onClicked: root.client.stationAction(row.station.id, "primary")
                }
            }
        }
    }
    GButton { text: "+ Add channel"; onClicked: root.client.addStation() }
    Clipboard { id: clipboard }
}
