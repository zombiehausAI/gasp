import QtQuick

Column {
    id: root
    required property var client
    property var fields: []
    property var edited: ({})
    spacing: 8
    width: parent ? parent.width : 0

    Repeater {
        model: root.fields
        delegate: Column {
            required property var modelData
            width: root.width
            spacing: 4
            Text { text: modelData[1]; color: Theme.muted; font.pixelSize: 12 }
            GField {
                objectName: "field-" + modelData[0]
                width: parent.width
                text: root.client.profile[modelData[0]] ?? ""
                onTextEdited: root.edited[modelData[0]] = modelData[0] === "Bitrate" ? Number(text) : text
            }
        }
    }
    GButton {
        text: "Save"
        primary: true
        enabled: root.client.connected
        onClicked: {
            if (Object.keys(root.edited).length)
                root.client.saveProfile(root.edited)
        }
    }
    Connections {
        target: root.client
        function onProfileChanged() { root.edited = ({}) }
    }
}
