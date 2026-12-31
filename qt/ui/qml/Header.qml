import QtQuick

Rectangle {
    id: header
    required property var client
    readonly property bool live: client.state.live === true
    height: 62
    color: Theme.header
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.headerBorder }

    Text {
        x: 24
        anchors.verticalCenter: parent.verticalCenter
        text: "Gasp Console"
        color: Theme.text
        font.pixelSize: 16
        font.weight: Font.Bold
    }

    Rectangle {
        objectName: "onAir"
        anchors.centerIn: parent
        width: badge.width + 44
        height: 34
        radius: 17
        color: header.live ? Theme.onAirBg : Theme.pill
        border.color: header.live ? "#80ff3344" : Theme.cardBorder
        Row {
            id: badge
            anchors.centerIn: parent
            spacing: 8
            Rectangle {
                width: 9; height: 9; radius: 5
                anchors.verticalCenter: parent.verticalCenter
                color: header.live ? Theme.onAir : "#555c6b"
                SequentialAnimation on scale {
                    running: header.live
                    loops: Animation.Infinite
                    onStopped: parent.scale = 1
                    NumberAnimation { from: 0.9; to: 1.2; duration: 1000 }
                    NumberAnimation { from: 1.2; to: 0.9; duration: 1000 }
                }
            }
            Text {
                text: header.live ? "ON AIR" : "OFFLINE"
                color: header.live ? Theme.onAir : Theme.muted
                font.pixelSize: 14
                font.weight: Font.Bold
                font.letterSpacing: 1.5
            }
        }
        MouseArea {
            anchors.fill: parent
            enabled: header.client.connected
            cursorShape: Qt.PointingHandCursor
            onClicked: header.client.setLive(!header.live)
        }
    }

    Row {
        anchors.right: parent.right
        anchors.rightMargin: 24
        anchors.verticalCenter: parent.verticalCenter
        spacing: 16
        GButton {
            objectName: "remotes"
            anchors.verticalCenter: parent.verticalCenter
            text: "🖧 Remote"
            onClicked: remoteDaemons.open()
            RemotesDialog { id: remoteDaemons }
        }
        ProfileMenu {
            anchors.verticalCenter: parent.verticalCenter
            client: header.client
        }
        GButton {
            anchors.verticalCenter: parent.verticalCenter
            visible: header.live
            text: "Web Player :" + header.client.state.port + " ↗"
            onClicked: Qt.openUrlExternally("http://" + header.client.host + ":" + header.client.state.port + "/")
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: "Current listeners " + header.client.listeners
            color: Theme.muted
            font.pixelSize: 12
        }
    }
}
