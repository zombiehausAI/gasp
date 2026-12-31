import QtQuick
import QtQuick.Controls.Basic

// Music folders and the indexed tracks, searched on the daemon.
Column {
    id: root
    required property var client
    readonly property var info: client.library
    readonly property var folders: info.folders || []
    property string folder: ""
    property string sort: "title"
    spacing: 8
    width: parent ? parent.width : 0

    function enqueue(body) {
        const station = client.state.activeStationId
        client.call("POST", "/v1/stations/" + station + "/queue", {}, body)
    }

    Item {
        width: parent.width
        height: 30
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: (root.info.tracks || 0).toLocaleString(Qt.locale(), "f", 0) + " tracks"
            color: Theme.muted
            font.pixelSize: 12
        }
        Row {
            anchors.right: parent.right
            spacing: 6
            GButton { text: "Rescan"; enabled: root.folders.length > 0; onClicked: root.client.call("POST", "/v1/library/scan", {}, {}) }
            GButton { objectName: "addFolder"; text: "+ Folder"; onClicked: picker.browse("") }
        }
    }
    Row {
        visible: !!root.info.scanning
        width: parent.width
        spacing: 6
        Text {
            width: parent.width - cancel.width - 6
            anchors.verticalCenter: parent.verticalCenter
            elide: Text.ElideMiddle
            text: "Indexing " + root.info.scanned + " / " + root.info.found + "  " + root.info.scanning
            color: Theme.yellow
            font.pixelSize: 11
        }
        GButton { id: cancel; flat_: true; text: "Cancel"; onClicked: root.client.call("POST", "/v1/library/scan/cancel", {}, {}) }
    }

    Flow {
        width: parent.width
        spacing: 6
        Repeater {
            model: root.folders
            delegate: Row {
                id: chip
                required property string modelData
                GButton {
                    text: "📁 " + chip.modelData.split("/").pop()
                    primary: root.folder === chip.modelData
                    ToolTip.visible: hovered
                    ToolTip.text: chip.modelData
                    onClicked: root.folder = root.folder === chip.modelData ? "" : chip.modelData
                }
                GButton {
                    flat_: true
                    property bool sure: false
                    text: sure ? "Remove?" : "✕"
                    onHoveredChanged: if (!hovered) sure = false
                    onClicked: {
                        if (sure) {
                            if (root.folder === chip.modelData)
                                root.folder = ""
                            root.client.call("DELETE", "/v1/library/folders", {}, { path: chip.modelData })
                        }
                        sure = !sure
                    }
                }
            }
        }
    }

    GField {
        id: search
        objectName: "search"
        width: parent.width
        placeholderText: "Search by title, artist, album or file name"
        onTextChanged: debounce.restart()
        Timer { id: debounce; interval: 120; onTriggered: tracks.query = root.filter() }
    }
    function filter() { return { search: search.text, folder: folder, sort: sort } }
    onFolderChanged: tracks.query = filter()
    onSortChanged: tracks.query = filter()

    Row {
        width: parent.width
        spacing: 6
        GCombo {
            width: 130
            model: [{ id: "title", name: "By title" }, { id: "artist", name: "By artist" }, { id: "duration", name: "By duration" }]
            onActivated: root.sort = currentValue
        }
        GButton {
            objectName: "enqueueAll"
            anchors.verticalCenter: parent.verticalCenter
            text: "+ Enqueue all " + tracks.total
            enabled: tracks.total > 0
            onClicked: root.enqueue({ addAll: { search: search.text, folder: root.folder } })
        }
    }

    AuditionStrip { client: root.client; width: parent.width }

    PagedList {
        id: tracks
        client: root.client
        path: "/v1/library"
        width: parent.width
        height: 320
        delegate: Rectangle {
            id: entry
            required property int index
            required property var model
            width: ListView.view.width
            height: 36
            radius: 6
            color: over.hovered ? Theme.input : "transparent"
            Component.onCompleted: if (!model.loaded) tracks.need(index)
            HoverHandler { id: over }
            TapHandler { onDoubleTapped: root.enqueue({ add: [entry.model.key] }) }
            Column {
                x: 6
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - 80
                PlainText { width: parent.width; elide: Text.ElideRight; text: entry.model.title; color: Theme.text; font.pixelSize: 12 }
                PlainText { width: parent.width; elide: Text.ElideRight; text: entry.model.artist; color: Theme.dim; font.pixelSize: 11 }
            }
            Row {
                anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                GButton {
                    visible: over.hovered
                    flat_: true
                    text: "🎧"
                    onClicked: root.client.call("POST", "/v1/audition", {}, { action: "start", track: entry.model.key })
                }
                GButton { flat_: true; text: "+"; onClicked: root.enqueue({ add: [entry.model.key] }) }
            }
        }
    }

    // Tracks appear while a scan runs, but not so often that the list jumps about.
    property int shown: -1
    Connections {
        target: root.client
        function onLibraryChanged() { if (!refresh.running) refresh.start() }
    }
    Timer {
        id: refresh
        interval: 700
        onTriggered: if (root.shown !== root.info.tracks) { root.shown = root.info.tracks; tracks.reload() }
    }

    FolderPicker {
        id: picker
        client: root.client
        onPicked: path => root.client.call("POST", "/v1/library/folders", {}, { path: path })
    }
}
