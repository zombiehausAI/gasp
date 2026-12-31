import QtQuick

// The daemon's Python plugins.
Column {
    id: root
    required property var client
    property var info: ({})
    spacing: 8
    width: parent ? parent.width : 0

    function refresh() { client.call("GET", "/v1/plugins", {}, {}, r => info = r) }
    function send(body) { client.call("POST", "/v1/plugins", {}, body, r => info = r) }

    Component.onCompleted: refresh()
    Timer { running: root.visible && root.client.connected; interval: 2000; repeat: true; onTriggered: root.refresh() }

    Repeater {
        model: (root.info.plugins || []).length
        delegate: Column {
            id: row
            required property int index
            readonly property var plugin: (root.info.plugins || [])[index] || ({})
            width: root.width
            spacing: 3
            PlainText {
                width: parent.width
                elide: Text.ElideRight
                text: (row.plugin.name || "") + (row.plugin.version ? " " + row.plugin.version : "")
                font.weight: Font.Bold
            }
            PlainText {
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 11
                text: row.plugin.description || ""
            }
            PlainText {
                visible: text !== ""
                width: parent.width
                wrapMode: Text.WrapAnywhere
                color: Theme.dim
                font.pixelSize: 10
                text: (row.plugin.log || []).slice(-4).join("\n")
            }
            GButton {
                primary: row.plugin.enabled === true
                text: !row.plugin.enabled ? "Off" : row.plugin.running ? "Running" : "Stopped"
                onClicked: root.send({ enable: row.plugin.id, on: !row.plugin.enabled })
            }
        }
    }
    PlainText {
        width: parent.width
        wrapMode: Text.WrapAnywhere
        color: Theme.dim
        font.pixelSize: 10
        text: "Plugins are Python files or folders in " + (root.info.directory || "") + ". They run with your own rights."
    }
    GButton { objectName: "reloadPlugins"; text: "Reload"; onClicked: root.send({ reload: true }) }
}
