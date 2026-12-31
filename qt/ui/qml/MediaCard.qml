import QtQuick
import QtQuick.Controls.Basic

// What is playing, what listeners think of it, and what has been played.
Column {
    id: root
    required property var client
    readonly property var player: client.player
    readonly property var info: client.history
    readonly property var reactions: info.reactions || ({})
    readonly property var items: info.items || []
    spacing: 8
    width: parent ? parent.width : 0

    // The station being shown, and whether its song comes from another application.
    readonly property var station: (client.state.stations || []).find(s => s.id === client.state.activeStationId) || ({})
    readonly property bool outside: station.SourceType !== undefined && station.SourceType !== 1

    function send(body) { client.call("POST", "/v1/history", {}, Object.assign({ station: info.station }, body)) }
    function control(action, extra) {
        client.call("POST", "/v1/stations/" + player.station + "/player", {}, Object.assign({ action: action }, extra || {}))
    }
    function remote(action) { client.call("POST", "/v1/nowplaying", {}, { action: action }) }
    readonly property bool usable: !outside || !!station.nowTitle
    function clock(ms) {
        const s = Math.max(0, Math.floor(ms / 1000))
        return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0")
    }

    // The cover of the built-in player's track, or of the other application's.
    property string art: ""
    readonly property string artKey: outside ? (station.nowTitle ? station.id + "/" + station.nowArt : "")
                                             : player.entry ? player.station + "/" + player.entry : ""
    onArtKeyChanged: {
        art = ""
        const wanted = artKey
        if (wanted)
            client.call("GET", "/v1/art", { station: outside ? station.id : player.station }, {}, reply => { if (wanted === root.artKey) root.art = reply.data })
    }
    Image {
        objectName: "cover"
        visible: root.art !== ""
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width, 160)
        height: visible ? width : 0
        sourceSize: Qt.size(320, 320)
        fillMode: Image.PreserveAspectFit
        source: root.art
    }
    PlainText {
        width: parent.width
        elide: Text.ElideRight
        font.pixelSize: 14
        font.weight: Font.Bold
        objectName: "nowTitle"
        text: (root.outside ? root.station.nowTitle : root.player.title) || "Nothing playing"
    }
    PlainText { width: parent.width; elide: Text.ElideRight; color: Theme.muted
        text: (root.outside ? root.station.nowArtist : root.player.artist) || "" }

    ParamSlider {
        visible: !root.outside && (root.player.duration || 0) > 0
        label: root.clock(root.player.position || 0)
        endText: root.clock(root.player.duration || 0)
        from: 0
        to: Math.max(1, (root.player.duration || 0) / 1000)
        step: 1
        decimals: 0
        value: (root.player.position || 0) / 1000
        onEdited: v => root.control("seek", { position: v * 1000 })
    }
    Row {
        spacing: 6
        GButton { text: "⏮"; enabled: root.usable; onClicked: root.outside ? root.remote("previous") : root.control("previous") }
        GButton {
            readonly property bool playing: root.outside ? root.station.nowPlaying === true : root.player.state === "playing"
            text: playing ? "⏸" : "▶"
            enabled: root.usable
            onClicked: root.outside ? root.remote("playpause") : root.control(playing ? "pause" : "play")
        }
        GButton { text: "⏭"; enabled: root.usable; onClicked: root.outside ? root.remote("next") : root.control("next") }
    }

    Row {
        spacing: 10
        PlainText { objectName: "reactionCounts"; anchors.verticalCenter: parent.verticalCenter
            text: "👍 " + (root.reactions.thumbsUp || 0) + "   ❤️ " + (root.reactions.heart || 0)
                  + "   👎 " + (root.reactions.thumbsDown || 0) }
        GButton { text: "Clear Current"; onClicked: root.send({ resetReactions: true }) }
    }

    Row {
        spacing: 6
        GButton { id: expand; objectName: "historyToggle"; checkable: true; text: "History (" + root.items.length + ")" }
        GButton { visible: expand.checked; text: "Clear History"; onClicked: root.send({ clear: true }) }
        GButton {
            visible: expand.checked
            primary: root.info.enabled === true
            text: root.info.enabled ? "Public" : "Hidden"
            onClicked: root.client.updateStation(root.info.station, { EnableSongHistory: !root.info.enabled })
        }
    }
    ListView {
        visible: expand.checked
        width: parent.width
        height: visible ? Math.min(contentHeight, 260) : 0
        clip: true
        spacing: 4
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        model: root.items
        delegate: Item {
            id: song
            required property var modelData
            width: ListView.view.width - 10
            height: 34
            Column {
                width: parent.width - remove.width - 6
                PlainText {
                    width: parent.width
                    elide: Text.ElideRight
                    text: song.modelData.artist ? song.modelData.artist + " - " + song.modelData.title : song.modelData.title
                }
                PlainText {
                    color: Theme.dim
                    font.pixelSize: 10
                    text: song.modelData.playedAt + "   👍 " + song.modelData.thumbsUp + "  ❤️ " + song.modelData.heart
                          + "  👎 " + song.modelData.thumbsDown
                }
            }
            GButton { id: remove; anchors.right: parent.right; flat_: true; text: "🗑"; onClicked: root.send({ remove: song.modelData.id }) }
        }
    }
}
