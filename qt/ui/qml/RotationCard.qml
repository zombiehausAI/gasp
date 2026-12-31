import QtQuick

// Bins of songs, and an hour of the queue built from them.
Column {
    id: root
    required property var client
    property var info: ({})
    property int chosen: 0
    readonly property var bins: info.bins || []
    readonly property var bin: bins[chosen] || ({ id: "", tracks: [] })
    spacing: 6
    width: parent ? parent.width : 0

    function refresh() { client.call("GET", "/v1/rotation", {}, {}, r => info = r) }
    function send(body, done) {
        client.call("POST", "/v1/rotation", {}, body, r => { info = r; if (done) done() })
    }
    Component.onCompleted: refresh()

    GButton {
        primary: root.info.Enabled === true
        text: root.info.Enabled ? "Rules armed" : "Rules bypassed"
        onClicked: root.send({ set: { Enabled: !root.info.Enabled } })
    }
    Flow {
        width: parent.width
        spacing: 4
        Repeater {
            model: root.bins
            delegate: GButton {
                required property var modelData
                required property int index
                primary: index === root.chosen
                text: modelData.title + " (" + modelData.tracks.length + ")"
                onClicked: root.chosen = index
            }
        }
    }
    ListView {
        width: parent.width
        height: Math.min(contentHeight, 160)
        clip: true
        model: root.bin.tracks
        delegate: Item {
            id: row
            required property string modelData
            required property int index
            width: ListView.view.width
            height: 26
            PlainText { anchors.verticalCenter: parent.verticalCenter; width: parent.width - 36; elide: Text.ElideRight; text: row.modelData }
            GButton {
                anchors.right: parent.right
                flat_: true
                text: "✕"
                onClicked: root.send({ remove: { bin: root.bin.id, index: row.index } })
            }
        }
    }
    GField {
        id: entry
        objectName: "rotationEntry"
        width: parent.width
        placeholderText: "Artist - Title (Enter)"
        onAccepted: root.send({ add: { bin: root.bin.id, track: text } }, () => entry.clear())
    }
    Row {
        spacing: 6
        GButton { text: "+ Now playing"; onClicked: root.send({ addPlaying: root.bin.id }) }
        GButton { text: "Clear bin"; onClicked: root.send({ clear: root.bin.id }) }
    }
    Row {
        width: parent.width
        spacing: 6
        GCombo {
            id: playlist
            width: parent.width - import_.width - 6
            model: root.client.playlists.map(n => ({ id: n, name: n }))
        }
        GButton {
            id: import_
            text: "Import"
            enabled: playlist.count > 0
            onClicked: root.send({ import: { bin: root.bin.id, playlist: playlist.currentValue } })
        }
    }
    ParamSlider {
        label: "Same artist no sooner than"
        unit: " min"
        from: 15
        to: 180
        step: 5
        decimals: 0
        value: root.info.ArtistSeparationMinutes ?? 60
        onEdited: v => root.send({ set: { ArtistSeparationMinutes: v } })
    }
    ParamSlider {
        label: "Same song no sooner than"
        unit: " min"
        from: 30
        to: 360
        step: 15
        decimals: 0
        value: root.info.TrackSeparationMinutes ?? 180
        onEdited: v => root.send({ set: { TrackSeparationMinutes: v } })
    }
    Text { text: "Clock wheel (Enter to save)"; color: Theme.muted; font.pixelSize: 11 }
    GField {
        width: parent.width
        text: root.info.ClockWheelTemplate || ""
        onAccepted: root.send({ set: { ClockWheelTemplate: text } })
    }
    GButton { objectName: "generate"; primary: true; text: "Queue one hour"; onClicked: root.send({ generate: true }) }
    PlainText { width: parent.width; wrapMode: Text.Wrap; color: Theme.dim; font.pixelSize: 11; text: root.info.report || "" }
}
