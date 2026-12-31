import QtQuick

// The gasp virtual sink: whatever plays into it can be put on air by itself.
Rectangle {
    id: root
    required property var client
    property var info: ({})
    height: content.height + 16
    radius: 8
    color: "transparent"
    border.color: Theme.cardBorderHover

    function refresh() { client.call("GET", "/v1/virtualsink", {}, {}, r => info = r) }
    function send(body) { client.call("POST", "/v1/virtualsink", {}, body, r => info = r) }
    Component.onCompleted: refresh()
    Timer { running: root.visible && root.client.connected; interval: 3000; repeat: true; onTriggered: root.refresh() }

    Column {
        id: content
        x: 8
        y: 8
        width: parent.width - 16
        spacing: 6
        Text { text: "Gasp virtual sink"; color: Theme.text; font.pixelSize: 12; font.weight: Font.Bold }
        PlainText {
            width: parent.width
            wrapMode: Text.Wrap
            color: Theme.muted
            font.pixelSize: 11
            text: root.info.problem ? root.info.problem
                : !root.info.created ? "Not set up. Setting it up also makes it this station's source."
                : root.info.onStation ? "✔ This station broadcasts what plays into it."
                : "Ready, but this station uses another source."
        }
        GButton {
            objectName: "setupSink"
            primary: true
            visible: !(root.info.created && root.info.onStation)
            enabled: root.info.available !== false
            text: root.info.created ? "Use it for this station" : "⚡ Set up"
            onClicked: root.send({ action: root.info.created ? "use" : "setup" })
        }
        Text {
            visible: root.info.created === true
            width: parent.width
            wrapMode: Text.WordWrap
            color: Theme.dim
            font.pixelSize: 10
            text: (root.info.apps || []).length ? "Applications playing now. One sent to the sink is no longer heard on your speakers."
                                                : "Start your music player and it will be listed here."
        }
        Repeater {
            model: root.info.created ? (root.info.apps || []) : []
            delegate: Item {
                id: app
                required property var modelData
                width: content.width
                height: 28
                PlainText {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - move.width - 8
                    elide: Text.ElideRight
                    font.pixelSize: 11
                    text: app.modelData.name
                }
                GButton {
                    id: move
                    objectName: "moveApp"
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                    primary: app.modelData.inGasp
                    text: app.modelData.inGasp ? "In the sink" : "Send"
                    onClicked: root.send({ move: app.modelData.index, toGasp: !app.modelData.inGasp })
                }
            }
        }
        Flow {
            visible: root.info.created === true
            width: parent.width
            spacing: 6
            GButton {
                primary: root.info.isDefault === true
                text: root.info.isDefault ? "Restore speakers" : "All system audio to it"
                onClicked: root.send({ action: root.info.isDefault ? "restore" : "default" })
            }
            GButton {
                property bool sure: false
                text: sure ? "Really remove?" : "Remove"
                onHoveredChanged: if (!hovered) sure = false
                onClicked: {
                    if (sure)
                        root.send({ action: "remove" })
                    sure = !sure
                }
            }
        }
    }
}
