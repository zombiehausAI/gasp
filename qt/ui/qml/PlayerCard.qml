import QtQuick
import QtQuick.Controls.Basic

// The selected station's built-in player and its queue.
Column {
    id: root
    required property var client
    readonly property var station: (client.state.stations || []).find(s => s.id === client.state.activeStationId)
    readonly property bool usable: station !== undefined && station.SourceType === 1
    readonly property var now: client.player
    readonly property string base: now.station ? "/v1/stations/" + now.station : ""
    spacing: 8
    width: parent ? parent.width : 0

    function control(body) { client.call("POST", base + "/player", {}, body) }
    function edit(body) { client.call("POST", base + "/queue", {}, body) }
    function time(ms) {
        const s = Math.floor((ms || 0) / 1000)
        const h = Math.floor(s / 3600)
        const rest = String(Math.floor(s / 60) % 60).padStart(h ? 2 : 1, "0") + ":" + String(s % 60).padStart(2, "0")
        return h ? h + ":" + rest : rest
    }

    Text {
        visible: !root.usable
        width: parent.width
        wrapMode: Text.WordWrap
        color: Theme.muted
        font.pixelSize: 12
        text: "This station captures other audio. To play files here, set its audio source to the built-in player."
    }
    GButton {
        visible: !root.usable && root.station !== undefined
        text: "Use the built-in player"
        onClicked: root.client.updateStation(root.station.id, { SourceType: 1 })
    }

    PlainText {
        width: parent.width
        elide: Text.ElideRight
        text: root.now.title || "Nothing playing"
        color: Theme.text
        font.pixelSize: 14
        font.weight: Font.DemiBold
    }
    PlainText { width: parent.width; elide: Text.ElideRight; text: root.now.artist || " "; color: Theme.muted; font.pixelSize: 12 }

    Slider {
        id: seek
        width: parent.width
        enabled: root.usable && !!root.now.entry
        to: Math.max(1, root.now.duration || 1)
        onPressedChanged: if (!pressed) root.control({ action: "seek", position: Math.round(value) })
        Binding on value { when: !seek.pressed; value: root.now.position || 0; restoreMode: Binding.RestoreNone }
    }
    Item {
        width: parent.width
        height: 14
        Text { text: root.time(seek.pressed ? seek.value : root.now.position); color: Theme.dim; font.pixelSize: 11 }
        Text { anchors.right: parent.right; text: root.time(root.now.duration); color: Theme.dim; font.pixelSize: 11 }
    }

    Row {
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: 6
        enabled: root.usable
        GButton { text: "⏮"; onClicked: root.control({ action: "previous" }) }
        GButton {
            objectName: "play"
            primary: true
            text: root.now.state === "playing" ? "⏸" : "▶"
            onClicked: root.control({ action: root.now.state === "playing" ? "pause" : "play" })
        }
        GButton { text: "⏹"; onClicked: root.control({ action: "stop" }) }
        GButton { text: "⏭"; onClicked: root.control({ action: "next" }) }
    }
    Flow {
        width: parent.width
        spacing: 6
        GButton { text: root.now.shuffle ? "Shuffle on" : "Shuffle off"; onClicked: root.control({ shuffle: !root.now.shuffle }) }
        GButton {
            text: ["Repeat off", "Repeat all", "Repeat one"][root.now.repeat || 0]
            onClicked: root.control({ repeat: ((root.now.repeat || 0) + 1) % 3 })
        }
        GButton {
            objectName: "monitor"
            text: root.now.monitor ? "🎧 Monitor on" : "🎧 Monitor off"
            onClicked: root.control({ monitor: !root.now.monitor })
        }
        GButton {
            text: root.now.fade > 0 ? "Fade " + root.now.fade + "s" : "Fade off"
            onClicked: root.control({ fade: root.now.fade > 0 ? 0 : 1.5 })
        }
        GButton {
            text: root.now.crossfade > 0 ? "X-Fade " + root.now.crossfade + "s" : "X-Fade off"
            onClicked: root.control({ crossfade: root.now.crossfade > 0 ? 0 : 3.5 })
        }
    }

    Row {
        width: parent.width
        spacing: 6
        GCombo {
            id: saved
            objectName: "playlists"
            width: parent.width - loadButton.width - moreButton.width - 12
            model: root.client.playlists.map(n => ({ id: n, name: n }))
            displayText: count ? currentText : "No saved playlists"
        }
        GButton {
            id: loadButton
            objectName: "loadPlaylist"
            text: "Load"
            enabled: root.usable && saved.count > 0
            onClicked: root.playlist({ action: "load", name: saved.currentValue })
        }
        GButton {
            id: moreButton
            text: "⋯"
            onClicked: more.open()
            Menu {
                id: more
                y: parent.height
                MenuItem { text: "Save queue as…"; enabled: root.now.total > 0; onTriggered: naming.ask("save", "") }
                MenuItem { text: "Add to queue"; enabled: saved.count > 0; onTriggered: root.playlist({ action: "merge", name: saved.currentValue }) }
                MenuItem { text: "Rename…"; enabled: saved.count > 0; onTriggered: naming.ask("rename", saved.currentValue) }
                MenuItem { text: "Duplicate"; enabled: saved.count > 0; onTriggered: root.playlist({ action: "duplicate", name: saved.currentValue }) }
                MenuItem { text: "Delete…"; enabled: saved.count > 0; onTriggered: naming.ask("delete", saved.currentValue) }
            }
        }
    }

    function playlist(body) {
        client.call("POST", "/v1/playlists", {}, Object.assign({ station: now.station }, body))
    }

    // One small dialog for the three actions that need a name or a confirmation.
    Popup {
        id: naming
        property string action
        property string target
        readonly property bool taken: action === "save"
            && root.client.playlists.some(n => n === field.text.trim() || n === field.text.trim() + ".m3u8")
        function ask(what, name) {
            action = what
            target = name
            field.text = what === "rename" ? name.replace(/\.[^.]+$/, "") : ""
            open()
            field.forceActiveFocus()
        }
        function accept() {
            if (action === "delete")
                root.playlist({ action: "delete", name: target })
            else if (!field.text.trim())
                return
            else if (action === "rename")
                root.playlist({ action: "rename", name: target, to: field.text })
            else
                root.playlist({ action: "save", name: field.text.trim(), overwrite: taken })
            close()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 360
        modal: true
        padding: 16
        background: Rectangle { radius: 16; color: Theme.card; border.color: Theme.cardBorderHover }
        Column {
            width: parent.width
            spacing: 10
            Text {
                width: parent.width
                wrapMode: Text.WrapAnywhere
                color: Theme.text
                font.pixelSize: 14
                text: naming.action === "save" ? "Save the queue as"
                      : naming.action === "rename" ? "Rename " + naming.target : "Delete " + naming.target + "?"
            }
            GField { id: field; visible: naming.action !== "delete"; width: parent.width; onAccepted: naming.accept() }
            Row {
                anchors.right: parent.right
                spacing: 6
                GButton { text: "Cancel"; onClicked: naming.close() }
                GButton {
                    primary: true
                    text: naming.action === "delete" ? "Delete" : naming.taken ? "Replace" : naming.action === "rename" ? "Rename" : "Save"
                    onClicked: naming.accept()
                }
            }
        }
    }

    AuditionStrip { client: root.client; width: parent.width }

    Item {
        width: parent.width
        height: 30
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: "Queue (" + (root.now.total || 0) + ")"
            color: Theme.muted
            font.pixelSize: 12
        }
        Row {
            anchors.right: parent.right
            GButton { flat_: true; text: "Reshuffle"; enabled: root.now.total > 1; onClicked: root.edit({ shuffle: true }) }
            GButton {
                flat_: true
                property bool sure: false
                text: sure ? "Clear all?" : "Clear"
                enabled: root.now.total > 0
                onClicked: { if (sure) root.edit({ clear: true }); sure = !sure }
                onHoveredChanged: if (!hovered) sure = false
            }
        }
    }
    PagedList {
        id: queue
        objectName: "queue"
        client: root.client
        path: root.base ? root.base + "/queue" : ""
        width: parent.width
        height: 280
        delegate: Rectangle {
            id: entry
            required property int index
            required property var model
            readonly property bool current: model.key !== "" && model.key === root.now.entry
            width: ListView.view.width
            height: 36
            radius: 6
            color: current ? Theme.onAirBg : over.hovered ? Theme.input : "transparent"
            Component.onCompleted: if (!model.loaded) queue.need(index)
            HoverHandler { id: over }
            TapHandler { onDoubleTapped: if (root.usable) root.control({ action: "play", entry: entry.model.key }) }
            Column {
                x: 6
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - (over.hovered ? 140 : 84)
                PlainText { width: parent.width; elide: Text.ElideRight; text: entry.model.title; color: entry.current ? Theme.onAir : Theme.text; font.pixelSize: 12 }
                PlainText { width: parent.width; elide: Text.ElideRight; text: entry.model.artist; color: Theme.dim; font.pixelSize: 11 }
            }
            Text {
                visible: !over.hovered
                anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                text: root.time(entry.model.duration)
                color: Theme.dim
                font.pixelSize: 11
            }
            Row {
                visible: over.hovered
                anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                GButton { flat_: true; text: "▶"; enabled: root.usable; onClicked: root.control({ action: "play", entry: entry.model.key }) }
                GButton {
                    flat_: true
                    text: "🎧"
                    onClicked: root.client.call("POST", "/v1/audition", {}, { action: "start", station: root.now.station, entry: entry.model.key })
                }
                GButton { flat_: true; text: "✏"; onClicked: retitle.ask(entry.model.key, entry.model.title, entry.model.artist) }
                GButton { flat_: true; text: "✕"; onClicked: root.edit({ remove: [entry.model.key] }) }
            }
        }
    }

    // What a queued track is announced as. The file itself is not changed.
    Popup {
        id: retitle
        focus: true
        property string entry
        function ask(key, title, artist) {
            entry = key
            titleField.text = title
            artistField.text = artist
            open()
            titleField.forceActiveFocus()
        }
        function accept() {
            if (!titleField.text.trim())
                return
            root.edit({ edit: { entry: entry, title: titleField.text, artist: artistField.text } })
            close()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 360
        modal: true
        padding: 16
        background: Rectangle { radius: 16; color: Theme.card; border.color: Theme.cardBorderHover }
        Column {
            width: parent.width
            spacing: 8
            Text { text: "Title and artist shown on air"; color: Theme.text; font.pixelSize: 14 }
            GField { id: titleField; objectName: "retitle"; width: parent.width; onAccepted: retitle.accept() }
            GField { id: artistField; width: parent.width; onAccepted: retitle.accept() }
            Row {
                anchors.right: parent.right
                spacing: 6
                GButton { text: "Cancel"; onClicked: retitle.close() }
                GButton { primary: true; text: "Save"; onClicked: retitle.accept() }
            }
        }
    }

    // The queue is per station; reload when it or the station changes.
    property string seen
    Connections {
        target: root.client
        function onPlayerChanged() {
            const key = root.now.station + "/" + root.now.revision
            if (key !== root.seen) {
                root.seen = key
                queue.reload()
            }
        }
    }
}
