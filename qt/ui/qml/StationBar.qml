import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: bar
    required property var client
    signal settingsRequested()
    readonly property var stations: client.state.stations || []
    readonly property var active: stations.find(s => s.id === client.state.activeStationId)
    // Three rows at most; many stations scroll, so that they never crowd out the console.
    height: scroller.height + 12
    color: Theme.header
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.headerBorder }

    Flickable {
        id: scroller
        objectName: "stationScroller"
        x: 16
        y: 6
        width: parent.width - 32 - controls.width - 12
        height: Math.min(flow.height, 3 * 34 + 2 * flow.spacing)
        contentHeight: flow.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height
        ScrollBar.vertical: ScrollBar { policy: scroller.interactive ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }

        Flow {
            id: flow
            width: parent.width - (scroller.interactive ? 12 : 0)
            spacing: 8

            Repeater {
                model: bar.stations
                delegate: Rectangle {
                    id: pill
                    required property var modelData
                    readonly property bool selected: modelData.id === bar.client.state.activeStationId
                    property bool confirming: false
                    objectName: "station-" + modelData.mount
                    width: content.width + 20
                    height: 34
                    radius: 8
                    color: selected ? Theme.selected : Theme.pill
                    border.color: selected ? Theme.accent : Theme.cardBorder

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: bar.client.stationAction(pill.modelData.id, "select")
                    }
                    Row {
                        id: content
                        x: 10
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 8
                        Rectangle {
                            width: 8; height: 8; radius: 4
                            anchors.verticalCenter: parent.verticalCenter
                            color: pill.modelData.live ? Theme.onAir : "#555c6b"
                            SequentialAnimation on opacity {
                                running: pill.modelData.live
                                loops: Animation.Infinite
                                onStopped: parent.opacity = 1
                                NumberAnimation { from: 1; to: 0.7; duration: 1000 }
                                NumberAnimation { from: 0.7; to: 1; duration: 1000 }
                            }
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: (pill.modelData.primary ? "★ " : "") + pill.modelData.name
                            color: Theme.text
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "/" + pill.modelData.mount
                            color: Theme.muted
                            font.pixelSize: 10
                            font.family: "monospace"
                        }
                        GButton {
                            anchors.verticalCenter: parent.verticalCenter
                            padding: 3
                            leftPadding: 8
                            font.pixelSize: 10
                            primary: pill.modelData.live
                            text: pill.modelData.live ? "ON AIR" : "OFF"
                            onClicked: bar.client.stationAction(pill.modelData.id, pill.modelData.live ? "stop" : "start")
                        }
                        GButton {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: !pill.modelData.primary
                            flat_: true
                            text: pill.confirming ? "Remove?" : "✕"
                            // Removing cannot be undone, so it takes a second click.
                            onClicked: {
                                if (pill.confirming)
                                    bar.client.removeStation(pill.modelData.id)
                                else
                                    pill.confirming = true
                            }
                            onHoveredChanged: if (!hovered) pill.confirming = false
                        }
                    }
                }
            }
    }
    }

    Row {
        id: controls
        anchors.right: parent.right
        anchors.rightMargin: 16
        y: 6
        spacing: 8
        Text {
            height: 34
            verticalAlignment: Text.AlignVCenter
            width: Math.min(implicitWidth, bar.width * 0.3)
            elide: Text.ElideRight
            textFormat: Text.PlainText
            visible: bar.active !== undefined
            text: bar.active ? "Selected Station: " + bar.active.name
                               + (bar.active.problem ? " — " + bar.active.problem : "") : ""
            color: bar.active && bar.active.problem ? Theme.yellow : Theme.muted
            font.pixelSize: 12
        }
        GButton {
            objectName: "newStation"
            text: "+ New Station"
            onClicked: bar.client.addStation()
        }
        GButton {
            text: "⚙️ Station Settings"
            onClicked: bar.settingsRequested()
        }
    }
}
