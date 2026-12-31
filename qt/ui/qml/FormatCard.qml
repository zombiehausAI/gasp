import QtQuick

// What the selected station broadcasts in.
Column {
    id: root
    required property var client
    readonly property var station: (client.state.stations || []).find(s => s.id === client.state.activeStationId)
    // Edits not yet saved, and which station they belong to.
    property var draft: ({ id: "", values: ({}) })
    readonly property var edited: station && draft.id === station.id ? draft.values : ({})
    function set(key, v) {
        if (station)
            draft = { id: station.id, values: Object.assign({}, edited, { [key]: v }) }
    }
    spacing: 8
    width: parent ? parent.width : 0

    FormatFields {
        client: root.client
        format: root.edited.AudioFormat ?? (root.station ? root.station.AudioFormat : "Mp3")
        bitrate: root.edited.Bitrate ?? (root.station ? root.station.Bitrate : 128)
        onFormatPicked: id => root.set("AudioFormat", id)
        onBitrateEdited: kbps => root.set("Bitrate", kbps)
    }
    GButton {
        objectName: "saveFormat"
        text: "Save"
        primary: true
        enabled: root.client.connected && Object.keys(root.edited).length > 0
        onClicked: {
            root.client.updateStation(root.station.id, root.edited)
            root.draft = { id: "", values: ({}) }
        }
    }
}
