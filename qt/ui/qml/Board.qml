import QtQuick
import QtQuick.Controls.Basic

// The card columns. Cards are positioned here rather than by layouts so that they can be
// picked up, moved between columns and animated into place.
Flickable {
    id: board
    readonly property var board_: board
    required property var client
    // Working copy of the layout: an array of arrays of card ids.
    property var columns: []
    property var collapsed: []
    property var options: ({}) // names, mode, left, right
    property string dragId: ""
    property point grab
    property point pointer
    property rect slot
    readonly property int gap: 18
    readonly property int headerHeight: 30
    property var places: [] // x and width of each column as shown
    readonly property var titles: ({
        "card-audio-routing": "Multi-Input Audio Mixer", "card-audio-processor": "FM Broadcast Processor & Mastering",
        "card-ai-dj": "AI Station Co-Host & Voice Tracker", "card-dj-eq": "Pro DJ Mixer & 10-Band EQ",
        "card-network-access": "Network & Internet Broadcasting", "card-station-manager": "Multi-Station Network & Channels",
        "card-station-settings": "Station Audio & Encoder Settings", "card-console-player": "Console Player & Transport",
        "card-playlist-manager": "Music Library & Playlist Manager", "card-playlist": "Playlist & Tracks (Legacy)",
        "card-vu-talk": "Master VU & Microphone", "card-voice-fx": "Phone-In Line & Voice FX",
        "card-queue": "Song Requests Queue", "card-chat": "Live Station Chat", "card-encoding": "Encoding & Broadcast",
        "card-media-player": "Media Player", "card-soundboard": "Soundboard", "card-polls": "DJ Live Polls & Battles",
        "card-web-branding": "Website Branding & Links", "card-plugins": "Plugins & Extensions",
        "card-dual-deck": "Dual Decks & Crossfader", "card-event-scheduler": "Automated Show Clock & Scheduler",
        "card-voice-tracking": "Voice-Tracking Transition Recorder", "card-multi-encoder": "Multi-Encoder & Relay Rack",
        "card-listener-inspector": "Live Listener Connections & IP Inspector",
        "card-silence-recovery": "Dead-Air Auto-Recovery & Alarm",
        "card-rotation-rules": "Music Rotation Rules & Category Bins", "card-stream-relay": "Stream Relaying & Multi-DJ Party Hub"
    })

    contentWidth: width
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    interactive: dragId === ""

    function syncCards() {
        const ids = [].concat(...columns)
        // Keep existing cards so that unsaved input survives a reorder.
        for (let i = cards.count - 1; i >= 0; --i)
            if (!ids.includes(cards.get(i).cardId))
                cards.remove(i)
        const present = []
        for (let i = 0; i < cards.count; ++i)
            present.push(cards.get(i).cardId)
        ids.filter(id => !present.includes(id)).forEach(id => cards.append({ cardId: id }))
        arrange()
    }

    function load() {
        if (dragId !== "")
            return
        columns = client.columns.map(c => Array.from(c))
        collapsed = Array.from(client.collapsed)
        options = client.layoutOptions
        syncCards()
    }

    // 1.x widths: the outer columns of a three-column console are fixed, the centre flexes.
    function widths() {
        const count = width <= 800 ? 1 : width <= 1200 ? Math.min(2, columns.length) : columns.length
        const space = Math.min(width - 48, count >= 4 ? width - 48 : 1700) - gap * (count - 1)
        if (count === 3) {
            const mode = options.mode || "Studio"
            if (mode === "Equal")
                return Array(3).fill(space / 3)
            const sides = { Studio: [310, 340], WideLeft: [420, 310], WideRight: [310, 440], CenterStage: [260, 280],
                            Custom: [options.left || 310, options.right || 340] }[mode] || [310, 340]
            return [sides[0], Math.max(240, space - sides[0] - sides[1]), sides[1]]
        }
        return Array(count).fill(space / Math.max(1, count))
    }

    function item(id) {
        for (let i = 0; i < repeater.count; ++i) {
            const card = repeater.itemAt(i)
            if (card && card.cardId === id)
                return card
        }
        return null
    }

    // Narrow windows show fewer columns than the layout has; the extra ones wrap below.
    function arrange() {
        const w = widths()
        if (!w.length || width <= 0)
            return
        const total = w.reduce((a, b) => a + b, 0) + gap * (w.length - 1)
        const left = (width - total) / 2
        const bottom = w.map(() => 18 + headerHeight)
        columns.forEach((ids, index) => {
            const shown = index % w.length
            const x = left + w.slice(0, shown).reduce((a, b) => a + b + gap, 0)
            ids.forEach(id => {
                const card = item(id)
                if (!card)
                    return
                card.width = w[shown]
                if (id === dragId)
                    slot = Qt.rect(x, bottom[shown], w[shown], card.height)
                else {
                    card.x = x
                    card.y = bottom[shown]
                }
                bottom[shown] += card.height + gap
            })
        })
        places = w.map((width, i) => ({ x: left + w.slice(0, i).reduce((a, b) => a + b + gap, 0), width: width }))
        contentHeight = Math.max(...bottom) + 56 // room for "+ Add Card"
    }

    // Puts the dragged card where the pointer is: the column under it, before the first card
    // whose middle is below it.
    function place() {
        const w = widths()
        const total = w.reduce((a, b) => a + b, 0) + gap * (w.length - 1)
        let x = (width - total) / 2
        let shown = 0
        while (shown < w.length - 1 && pointer.x > x + w[shown] + gap / 2)
            x += w[shown++] + gap
        const candidates = columns.map((c, i) => i).filter(i => i % w.length === shown)
        let target = candidates[0]
        let index = 0
        for (const c of candidates) {
            const others = columns[c].filter(id => id !== dragId)
            let at = 0
            while (at < others.length) {
                const card = item(others[at])
                if (card && pointer.y < card.y + card.height / 2)
                    break
                ++at
            }
            target = c
            index = at
            const last = others.length ? item(others[others.length - 1]) : null
            if (at < others.length || !last || pointer.y < last.y + last.height + gap)
                break
        }
        const next = columns.map(c => c.filter(id => id !== dragId))
        next[target].splice(index, 0, dragId)
        if (JSON.stringify(next) !== JSON.stringify(columns)) {
            columns = next
            arrange()
        }
    }

    function follow() {
        const card = item(dragId)
        if (!card)
            return
        card.x = pointer.x - grab.x
        card.y = pointer.y - grab.y
    }

    function startDrag(id, at) {
        const card = item(id)
        grab = Qt.point(at.x - card.x, at.y - card.y)
        pointer = at
        dragId = id
        arrange()
    }

    function moveDrag(at) {
        pointer = at
        follow()
        place()
    }

    function finishDrag() {
        const id = dragId
        dragId = ""
        arrange()
        if (id !== "")
            client.saveLayout(columns, collapsed)
    }

    function removeCard(id) {
        columns = columns.map(c => c.filter(card => card !== id))
        client.saveLayout(columns, collapsed)
        syncCards()
    }

    // New cards go to the column with the fewest.
    function addCard(id) {
        if ([].concat(...columns).includes(id))
            return
        const next = columns.map(c => Array.from(c))
        let shortest = 0
        next.forEach((c, i) => { if (c.length < next[shortest].length) shortest = i })
        next[shortest].push(id)
        columns = next
        client.saveLayout(columns, collapsed)
        syncCards()
    }

    function defaultName(index) {
        const count = columns.length
        const named = count === 2 ? ["Left Deck", "Right Deck"] : count === 3 ? ["Left Column", "Center Stage", "Right Console"] : []
        return named[index] || "Column " + (index + 1)
    }
    function save(changes) {
        client.saveLayoutOptions(columns, collapsed, changes)
    }
    function setOption(key, value) {
        const next = Object.assign({}, options)
        next[key] = value
        options = next
        const change = {}
        change[key] = value
        save(change)
        arrange()
    }
    function setColumnName(index, name) {
        const names = columns.map((c, i) => (options.names || [])[i] || "")
        names[index] = name.trim().slice(0, 60)
        setOption("names", names)
    }
    // Shrinking moves the cards of the columns that go to the end of the last one that stays.
    function setColumnCount(count) {
        if (count < 2 || count > 6)
            return
        const next = columns.slice(0, count).map(c => Array.from(c))
        while (next.length < count)
            next.push([])
        columns.slice(count).forEach(c => next[count - 1].push(...c))
        columns = next
        client.saveLayout(columns, collapsed)
        syncCards()
    }
    // Its cards go to the neighbour on the left, or to the new first column.
    function removeColumn(index) {
        if (columns.length <= 2)
            return
        const next = columns.map(c => Array.from(c))
        const gone = next.splice(index, 1)[0]
        next[Math.max(0, index - 1)].push(...gone)
        columns = next
        const names = Array.from(options.names || [])
        names.splice(index, 1)
        options = Object.assign({}, options, { names: names })
        save({ names: names })
        syncCards()
    }

    function toggleCollapsed(id) {
        collapsed = collapsed.includes(id) ? collapsed.filter(c => c !== id) : collapsed.concat(id)
        client.saveLayout(columns, collapsed)
    }

    onWidthChanged: arrange()
    Component.onCompleted: load()
    Connections {
        target: board.client
        function onLayoutChanged() { board.load() }
    }

    // Scroll when a card is held near the top or bottom edge.
    Timer {
        running: board.dragId !== ""
        interval: 16
        repeat: true
        onTriggered: {
            const y = board.pointer.y - board.contentY
            const step = y < 50 ? -10 : y > board.height - 50 ? 10 : 0
            const next = Math.max(0, Math.min(board.contentY + step, board.contentHeight - board.height))
            if (step && next !== board.contentY) {
                board.pointer = Qt.point(board.pointer.x, board.pointer.y + next - board.contentY)
                board.contentY = next
                board.follow()
                board.place()
            }
        }
    }

    Rectangle {
        visible: board.dragId !== ""
        x: board.slot.x
        y: board.slot.y
        width: board.slot.width
        height: board.slot.height
        radius: 16
        color: "#0fff3344"
        border.color: "#80ff3344"
        border.width: 2
    }

    ListModel { id: cards }

    Repeater {
        id: repeater
        model: cards
        delegate: Card {
            id: delegate
            required property var model
            cardId: model.cardId
            title: board.titles[cardId] || cardId
            collapsed: board.collapsed.includes(cardId)
            dragged: board.dragId === cardId
            z: dragged ? 10 : 1
            onHeightChanged: Qt.callLater(board.arrange)
            onCollapseToggled: board.toggleCollapsed(cardId)
            onRemoveRequested: board.removeCard(cardId)
            onDragStarted: at => board.startDrag(cardId, at)
            onDragMoved: at => board.moveDrag(at)
            onDragFinished: board.finishDrag()
            Behavior on x { enabled: !delegate.dragged; NumberAnimation { duration: 250; easing.type: Easing.OutCubic } }
            Behavior on y { enabled: !delegate.dragged; NumberAnimation { duration: 250; easing.type: Easing.OutCubic } }

            Loader {
                width: parent.width
                sourceComponent: delegate.cardId === "card-vu-talk" ? vu
                               : delegate.cardId === "card-web-branding" ? branding
                               : delegate.cardId === "card-encoding" ? encoding
                               : delegate.cardId === "card-station-settings" ? station
                               : delegate.cardId === "card-console-player" || delegate.cardId === "card-playlist" ? player
                               : delegate.cardId === "card-dj-eq" ? equaliser
                               : delegate.cardId === "card-soundboard" ? sounds
                               : delegate.cardId === "card-chat" ? chat
                               : delegate.cardId === "card-polls" ? polls
                               : delegate.cardId === "card-queue" ? requests
                               : delegate.cardId === "card-media-player" ? media
                               : delegate.cardId === "card-audio-processor" ? processor
                               : delegate.cardId === "card-audio-routing" ? mixer
                               : delegate.cardId === "card-playlist-manager" ? music
                               : delegate.cardId === "card-listener-inspector" ? audience
                               : delegate.cardId === "card-silence-recovery" ? watchdog
                               : delegate.cardId === "card-event-scheduler" ? schedule
                               : delegate.cardId === "card-stream-relay" ? relay
                               : delegate.cardId === "card-voice-fx" ? voice
                               : delegate.cardId === "card-plugins" ? extensions
                               : delegate.cardId === "card-station-manager" ? channels
                               : delegate.cardId === "card-network-access" ? network
                               : delegate.cardId === "card-rotation-rules" ? binsCard
                               : delegate.cardId === "card-voice-tracking" ? voiceTracking : pending
            }
        }
        onItemAdded: Qt.callLater(board.arrange)
    }

    Component { id: audience; ListenersCard { client: board.client } }
    Component { id: watchdog; WatchdogCard { client: board.client } }
    Component { id: schedule; SchedulerCard { client: board.client } }
    Component { id: relay; RelayCard { client: board.client } }
    Component { id: voice; VoiceCard { client: board.client } }
    Component { id: extensions; PluginsCard { client: board.client } }
    Component { id: channels; StationsCard { client: board.client } }
    Component { id: network; NetworkCard { client: board.client } }
    Component { id: binsCard; RotationCard { client: board.client } }
    Component { id: voiceTracking; VoiceTrackCard { client: board.client } }
    Component { id: vu; VuCard { client: board.client } }
    Component { id: mixer; MixerCard { client: board.client } }
    Component { id: equaliser; EqCard { client: board.client } }
    Component { id: sounds; SoundCard { client: board.client } }
    Component { id: chat; ChatCard { client: board.client } }
    Component { id: polls; PollCard { client: board.client } }
    Component { id: requests; RequestsCard { client: board.client } }
    Component { id: media; MediaCard { client: board.client } }
    Component { id: processor; ProcessorCard { client: board.client } }
    Component { id: player; PlayerCard { client: board.client } }
    Component { id: music; LibraryCard { client: board.client } }
    Component { id: station; StationCard { client: board.client } }

    // Column headings: name, number of cards, rename and remove.
    Repeater {
        model: board.places.length
        delegate: Item {
            id: heading
            required property int index
            readonly property var place: board.places[index] || ({ x: 0, width: 0 })
            property bool editing: false
            x: place.x
            y: 12
            width: place.width
            height: board.headerHeight
            Row {
                visible: !heading.editing
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                PlainText {
                    anchors.verticalCenter: parent.verticalCenter
                    text: (board.options.names || [])[heading.index] || board.defaultName(heading.index)
                    color: Theme.muted
                    font.pixelSize: 12
                    font.weight: Font.Bold
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: (board.columns[heading.index] || []).length
                    color: Theme.dim
                    font.pixelSize: 11
                }
                GButton {
                    flat_: true
                    text: "✎"
                    onClicked: {
                        rename.text = (board.options.names || [])[heading.index] || board.defaultName(heading.index)
                        heading.editing = true
                        rename.forceActiveFocus()
                    }
                }
            }
            GField {
                id: rename
                visible: heading.editing
                width: parent.width
                maximumLength: 60
                onAccepted: { board.setColumnName(heading.index, text); heading.editing = false }
                Keys.onEscapePressed: heading.editing = false
            }
            GButton {
                anchors.right: parent.right
                visible: !heading.editing && board.columns.length > 2
                flat_: true
                text: "✕"
                onClicked: board.removeColumn(heading.index)
            }
        }
    }

    GButton {
        objectName: "columnsButton"
        x: 140
        y: board.contentHeight - 50
        visible: board.client.connected
        text: "📐 Columns"
        onClicked: columnsMenu.open()
        ColumnsMenu { id: columnsMenu; board: board_; y: -implicitHeight - 4 }
    }
    GButton {
        x: 24
        y: board.contentHeight - 50
        visible: board.client.connected
        text: "+ Add Card"
        onClicked: menu.open()
        Menu {
            id: menu
            y: -implicitHeight
            height: Math.min(implicitHeight, 420)
            Repeater {
                model: Object.keys(board.titles).filter(id => ![].concat(...board.columns).includes(id))
                delegate: MenuItem {
                    required property string modelData
                    text: board.titles[modelData]
                    onTriggered: board.addCard(modelData)
                }
            }
        }
    }
    Component { id: branding; BrandingCard { client: board.client } }
    Component {
        id: encoding
        SettingsCard { client: board.client; fields: [["Bitrate", "MP3 bitrate (kbit/s)"]] }
    }
    Component {
        id: pending
        Text {
            text: "Not built yet in 2.0"
            color: Theme.dim
            font.pixelSize: 12
        }
    }
}
