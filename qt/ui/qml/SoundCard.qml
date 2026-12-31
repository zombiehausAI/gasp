import QtQuick

// One button per sound. They play on air over the selected station and on the daemon machine.
Column {
    id: root
    required property var client
    readonly property var info: client.soundboard
    readonly property real cell: (width - 12) / 3
    spacing: 8
    width: parent ? parent.width : 0

    function send(body) { client.call("POST", "/v1/soundboard", {}, body) }

    Grid {
        columns: 3
        spacing: 6
        Repeater {
            model: root.info.builtin || []
            delegate: GButton {
                required property string modelData
                objectName: "sound-" + modelData
                width: root.cell
                leftPadding: 4
                rightPadding: 4
                text: modelData
                onClicked: root.send({ play: modelData })
            }
        }
        Repeater {
            model: root.info.custom || []
            delegate: GButton {
                id: own
                required property var modelData
                required property int index
                property bool removing: false
                objectName: "custom-" + index
                width: root.cell
                leftPadding: 4
                rightPadding: 4
                clip: true
                text: removing ? "Remove?" : modelData.Name
                primary: removing
                // Press and hold to remove.
                onPressAndHold: removing = true
                onHoveredChanged: if (!hovered) removing = false
                onClicked: root.send(removing ? { remove: index } : { custom: index })
            }
        }
    }
    GButton { text: "+ Add sound"; onClicked: picker.browse("") }
    Text {
        visible: (root.info.custom || []).length > 0
        text: "Press and hold one of yours to remove it"
        color: Theme.dim
        font.pixelSize: 11
    }
    ParamSlider {
        label: "Volume"
        unit: "%"
        from: 0
        to: 150
        step: 1
        decimals: 0
        value: root.info.volume ?? 100
        onEdited: v => root.send({ volume: v })
    }

    FolderPicker {
        id: picker
        client: root.client
        audioFiles: true
        onPicked: path => root.send({ add: { name: path.split("/").pop().replace(/\.[^.]+$/, "").slice(0, 60), path: path } })
    }
}
