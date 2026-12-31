import QtQuick
import QtQuick.Controls.Basic

// A list over a daemon query of any size: rows are fetched a page at a time as they come into
// view, and only visible rows have items.
ListView {
    id: list
    required property var client
    property string path
    property var query: ({})
    property int total: 0
    readonly property int pageSize: 100
    property var requested: ({})
    property int generation: 0

    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}
    model: ListModel { id: rows }

    function reload() {
        ++generation
        requested = ({})
        fetch(Math.max(0, Math.floor(indexAt(0, contentY) / pageSize)), true)
    }

    function fetch(page, fresh) {
        if (!client || !client.connected || !path || (!fresh && requested[page]))
            return
        requested[page] = true
        const mine = generation
        client.call("GET", path, Object.assign({ offset: page * pageSize, limit: pageSize }, query), {}, reply => {
            if (mine !== generation)
                return // the question has changed since
            total = reply.total
            while (rows.count > total)
                rows.remove(rows.count - 1)
            while (rows.count < total)
                rows.append({ loaded: false, key: "", title: "", artist: "", duration: 0 })
            reply.tracks.forEach((t, i) => rows.set(page * pageSize + i,
                { loaded: true, key: t.id, title: t.title, artist: t.artist, duration: t.duration }))
            // Other pages may be stale; fetch them again when they are next shown.
            if (fresh && page > 0 && total <= page * pageSize)
                fetch(Math.max(0, Math.ceil(total / pageSize) - 1), true)
        })
    }

    function need(row) { fetch(Math.floor(row / pageSize), false) }

    onPathChanged: reload()
    onQueryChanged: reload()
    Component.onCompleted: reload()
    Connections {
        target: list.client
        function onConnectedChanged() { list.reload() }
    }
}
