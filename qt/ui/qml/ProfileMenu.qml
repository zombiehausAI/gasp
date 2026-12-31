import QtQuick
import QtQuick.Controls.Basic

// Choosing, copying and deleting profiles.
GButton {
    id: button
    required property var client
    property var profiles: []
    objectName: "profiles"
    text: "👤 " + (client.state.profile || "Default") + " ▾"
    enabled: client.connected

    function send(method, body) {
        client.call(method, "/v1/profiles", {}, body, reply => button.profiles = reply.profiles)
    }
    onClicked: {
        send("GET", {})
        popup.open()
    }

    Popup {
        id: popup
        focus: true
        y: button.height + 6
        x: button.width - width
        width: 300
        padding: 12
        background: Rectangle { radius: 12; color: Theme.card; border.color: Theme.cardBorderHover }
        Column {
            width: parent.width
            spacing: 6
            Repeater {
                model: button.profiles
                delegate: Item {
                    id: entry
                    required property string modelData
                    readonly property bool current: modelData === button.client.state.profile
                    width: parent.width
                    height: 30
                    GButton {
                        width: parent.width - (remove.visible ? remove.width + 6 : 0)
                        primary: entry.current
                        text: entry.modelData
                        onClicked: {
                            if (!entry.current)
                                button.send("POST", { action: "switch", name: entry.modelData })
                            popup.close()
                        }
                    }
                    GButton {
                        id: remove
                        property bool sure: false
                        visible: !entry.current && entry.modelData !== "Default"
                        anchors.right: parent.right
                        flat_: true
                        text: sure ? "Delete?" : "✕"
                        onHoveredChanged: if (!hovered) sure = false
                        onClicked: {
                            if (sure)
                                button.send("POST", { action: "delete", name: entry.modelData })
                            sure = !sure
                        }
                    }
                }
            }
            GField {
                id: name
                width: parent.width
                placeholderText: "Name for a copy of this profile"
                onAccepted: copy.clicked()
            }
            GButton {
                id: copy
                text: "Save as new profile"
                enabled: name.text.trim().length > 0
                onClicked: {
                    button.send("POST", { action: "copy", name: name.text })
                    name.text = ""
                }
            }
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                text: "Switching profiles interrupts any station that is on air."
                color: Theme.dim
                font.pixelSize: 11
            }
        }
    }
}
