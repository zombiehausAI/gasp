import QtQuick
import QtQuick.Controls.Basic

ApplicationWindow {
    id: window
    width: 1400
    height: 900
    minimumWidth: 900
    minimumHeight: 600
    visible: true
    title: "Gasp Console"
    color: Theme.bg

    DaemonClient { id: client }
    Binding {
        target: Theme
        property: "accent"
        value: coverColours.colours.accent || client.profile.AccentColor || "#ef4444"
    }
    Binding {
        target: Theme
        property: "palette"
        value: client.state.theme || ({})
    }

    Binding {
        target: Theme
        property: "art"
        value: coverColours.colours
    }
    CoverColours {
        id: coverColours
        client: client
    }

    Header {
        id: header
        client: client
        width: parent.width
        z: 2
    }
    StationBar {
        id: stationBar
        client: client
        anchors.top: header.bottom
        width: parent.width
        z: 2
        onSettingsRequested: board.addCard("card-station-settings")
    }
    Rectangle {
        id: banner
        anchors.top: stationBar.bottom
        width: parent.width
        height: visible ? 30 : 0
        visible: !client.connected || client.error !== ""
        color: Theme.onAirBg
        z: 2
        Text {
            anchors.centerIn: parent
            color: Theme.text
            font.pixelSize: 12
            text: client.error !== "" ? client.error : "Not connected to gaspd. Retrying…"
        }
    }
    Board {
        id: board
        objectName: "board"
        client: client
        anchors.top: banner.bottom
        anchors.bottom: parent.bottom
        width: parent.width
    }
}
