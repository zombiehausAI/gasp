import QtQuick
import QtQuick.Controls.Basic

// Chooses a folder on the daemon's machine, which for a remote console is not this one.
Popup {
    id: picker
    required property var client
    property string path
    property string parentPath
    property var names: []
    signal picked(string path)

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 520
    height: 460
    modal: true
    padding: 16
    background: Rectangle { radius: 16; color: Theme.card; border.color: Theme.cardBorderHover }

    function browse(to) {
        client.call("GET", "/v1/fs", to ? { path: to } : {}, {}, reply => {
            path = reply.path
            parentPath = reply.parent
            names = reply.folders
            open()
        })
    }

    Column {
        width: parent.width
        spacing: 8
        Text { text: "Add a music folder"; color: Theme.text; font.pixelSize: 15; font.weight: Font.DemiBold }
        Row {
            width: parent.width
            spacing: 6
            GButton { id: up; text: "↑"; onClicked: picker.browse(picker.parentPath) }
            GField {
                width: parent.width - up.width - 6
                text: picker.path
                onAccepted: picker.browse(text)
            }
        }
        ListView {
            width: parent.width
            height: 300
            clip: true
            model: picker.names
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property string modelData
                width: ListView.view.width
                contentItem: Text { text: "📁 " + row.modelData; color: Theme.text; font.pixelSize: 12; elide: Text.ElideRight }
                background: Rectangle { radius: 6; color: row.hovered ? Theme.input : "transparent" }
                onClicked: picker.browse((picker.path === "/" ? "" : picker.path) + "/" + row.modelData)
            }
        }
        Row {
            anchors.right: parent.right
            spacing: 6
            GButton { text: "Cancel"; onClicked: picker.close() }
            GButton {
                text: "Add this folder"
                primary: true
                onClicked: { picker.picked(picker.path); picker.close() }
            }
        }
    }
}
