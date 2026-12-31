import QtQuick

// How listeners reach the stream.
Column {
    id: root
    required property var client
    property var info: ({})
    spacing: 6
    width: parent ? parent.width : 0

    function refresh() { client.call("GET", "/v1/network", {}, {}, r => info = r) }
    function send(body) { client.call("POST", "/v1/network", {}, body, r => info = r) }
    Component.onCompleted: refresh()
    Timer { running: root.visible && root.client.connected; interval: 3000; repeat: true; onTriggered: root.refresh() }

    Repeater {
        model: [["This machine", "local"], ["Your network", "lan"], ["Internet", "internet"], ["For VLC and other players", "stream"]]
        delegate: Item {
            id: address
            required property var modelData
            readonly property string value: root.info[modelData[1]] || ""
            visible: value !== ""
            width: root.width
            height: 34
            Text { text: address.modelData[0]; color: Theme.muted; font.pixelSize: 10 }
            PlainText { y: 14; width: parent.width - 120; elide: Text.ElideMiddle; text: address.value; font.pixelSize: 11 }
            Row {
                anchors.right: parent.right
                spacing: 4
                GButton { text: "Copy"; onClicked: clipboard.put(address.value) }
                // A link on "this machine" means the daemon's.
                GButton {
                    text: "Open"
                    onClicked: Qt.openUrlExternally(address.modelData[1] === "local"
                                                    ? address.value.replace("localhost", root.client.host) : address.value)
                }
            }
        }
    }
    GButton {
        objectName: "upnp"
        primary: root.info.upnp === true
        text: root.info.upnp ? "Open port on router: on" : "Open port on router: off"
        onClicked: root.send({ upnp: !root.info.upnp })
    }
    Row {
        spacing: 6
        Text { anchors.verticalCenter: parent.verticalCenter; text: root.info.status || ""; color: Theme.dim; font.pixelSize: 11 }
        GButton { visible: root.info.upnp === true; text: "Retry"; onClicked: root.send({ refresh: true }) }
    }
    GButton {
        primary: root.info.restrict === true
        text: root.info.restrict ? "Local network only: on" : "Local network only: off"
        onClicked: root.send({ restrict: !root.info.restrict })
    }
    Text { text: "Port (changing it restarts the engine)"; color: Theme.muted; font.pixelSize: 11 }
    Row {
        spacing: 6
        GField {
            id: port
            objectName: "port"
            width: 80
            validator: IntValidator { bottom: 1024; top: 65535 }
            placeholderText: root.info.port || ""
        }
        GButton {
            text: "Apply"
            enabled: port.acceptableInput
            onClicked: { root.send({ port: Number(port.text) }); port.clear() }
        }
    }
    Text { text: "Public address, if you have your own"; color: Theme.muted; font.pixelSize: 11 }
    Row {
        width: parent.width
        spacing: 6
        GField { id: custom; width: parent.width - save.width - 6; placeholderText: root.info.customUrl || "radio.example.org" }
        GButton { id: save; text: "Set"; onClicked: { root.send({ customUrl: custom.text }); custom.clear() } }
    }
    Row {
        spacing: 6
        GButton {
            primary: root.info.https === true
            text: "Use https"
            onClicked: root.send({ https: !root.info.https })
        }
        GButton {
            primary: root.info.reverseProxy === true
            text: "Behind a proxy"
            onClicked: root.send({ reverseProxy: !root.info.reverseProxy })
        }
    }
    Clipboard { id: clipboard }
}
