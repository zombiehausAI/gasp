import QtQuick

// Settings of the selected station.
Column {
    id: root
    required property var client
    readonly property var station: (client.state.stations || []).find(s => s.id === client.state.activeStationId)
    readonly property var sources: [
        { id: 3, name: "System mix (everything you hear)" }, { id: 0, name: "One application" },
        { id: 2, name: "Audio device" }, { id: 1, name: "Built-in player" },
        { id: 4, name: "Icecast ingest (a DJ streams in)" }]
    // Edits not yet saved, and which station they belong to; another station never sees them.
    property var draft: ({ id: "", values: ({}) })
    readonly property var edited: station && draft.id === station.id ? draft.values : ({})
    spacing: 6
    width: parent ? parent.width : 0

    function value(key) { return edited[key] ?? (station ? station[key] : "") }
    function set(key, v) {
        if (station)
            draft = { id: station.id, values: Object.assign({}, edited, { [key]: v }) }
    }

    // The saved choice stays listed even while that app or device is absent.
    function choices(list, key) {
        const out = list.map(e => ({ id: e.id, name: e.name }))
        const current = value(key)
        if (current && !out.some(e => e.id === current))
            out.unshift({ id: current, name: current + " (not running)" })
        const seen = []
        return out.filter(e => !seen.includes(e.id) && seen.push(e.id))
    }

    component Label: Text { color: Theme.muted; font.pixelSize: 12 }

    Label { text: "Station name" }
    GField { width: parent.width; text: root.value("Name") || root.value("name"); onTextEdited: root.set("Name", text) }
    Label { text: "Mount point" }
    GField {
        width: parent.width
        text: root.edited.MountPoint ?? (root.station ? root.station.mount : "")
        onTextEdited: root.set("MountPoint", text)
    }
    Label { text: "Audio source" }
    GCombo {
        width: parent.width
        model: root.sources
        currentIndex: root.sources.findIndex(s => s.id === root.value("SourceType"))
        onActivated: root.set("SourceType", currentValue)
    }
    Label { visible: app.visible; text: "Application (start it playing to list it)" }
    GCombo {
        id: app
        visible: root.value("SourceType") === 0
        width: parent.width
        model: root.choices(root.client.targets.apps || [], "TargetProcessName")
        currentIndex: model.findIndex(e => e.id === root.value("TargetProcessName"))
        onActivated: root.set("TargetProcessName", currentValue)
    }
    Label { visible: device.visible; text: "Device" }
    GCombo {
        id: device
        visible: root.value("SourceType") === 2
        width: parent.width
        model: root.choices((root.client.targets.sources || []).concat(
                   (root.client.targets.sinks || []).map(s => ({ id: s.id, name: "Output of " + s.name }))), "CaptureDeviceId")
        currentIndex: model.findIndex(e => e.id === root.value("CaptureDeviceId"))
        onActivated: root.set("CaptureDeviceId", currentValue)
    }
    // What to give the DJ's software (BUTT, Mixxx, ffmpeg...).
    Column {
        visible: root.station !== undefined && root.station.SourceType === 4 && root.value("SourceType") === 4
        width: parent.width
        spacing: 4
        Label { text: root.station && root.station.dj ? "DJ connected" : "For the DJ's software (Icecast 2)" }
        PlainText {
            width: parent.width
            wrapMode: Text.WrapAnywhere
            text: root.station ? (root.station.dj
                  || "Server " + root.client.host + ", port " + root.client.state.port + ", mount /" + root.station.mount
                  + ", user source") : ""
        }
        Row {
            width: parent.width
            spacing: 6
            GField {
                id: password
                width: parent.width - reveal.width - 6
                echoMode: reveal.shown ? TextInput.Normal : TextInput.Password
                text: root.value("IngestPassword")
                onTextEdited: root.set("IngestPassword", text)
            }
            GButton {
                id: reveal
                property bool shown: false
                text: shown ? "Hide" : "Show"
                onClicked: shown = !shown
            }
        }
    }
    Label { text: "Format" }
    GCombo {
        width: parent.width
        model: [{ id: "Mp3", name: "MP3" }, { id: "Aac", name: "AAC" }, { id: "Opus", name: "Opus (Ogg)" }, { id: "Flac", name: "FLAC (lossless, Ogg)" }]
        currentIndex: Math.max(0, ["Mp3", "Aac", "Opus", "Flac"].indexOf(root.value("AudioFormat")))
        onActivated: root.set("AudioFormat", currentValue)
    }
    Label { text: "Bitrate (kbit/s)" }
    GField {
        width: parent.width
        text: root.value("Bitrate")
        onTextEdited: root.set("Bitrate", Number(text))
    }
    GButton {
        objectName: "saveStation"
        text: "Save"
        primary: true
        enabled: root.client.connected && Object.keys(root.edited).length > 0
        onClicked: root.client.updateStation(root.station.id, root.edited)
    }
    Connections {
        target: root.client
        // Forget edits once the daemon reports them saved.
        function onStateChanged() {
            const s = root.station
            if (s && Object.keys(root.edited).every(k => root.edited[k] === (k === "Name" ? s.name : k === "MountPoint" ? s.mount : s[k])))
                root.draft = ({ id: "", values: ({}) })
        }
    }
}
