import QtQuick

// The colours of the cover on air, for dynamic theming.
QtObject {
    id: root
    required property var client
    property var colours: ({})
    readonly property bool wanted: client.profile.EnableDynamicBackdrop === true
    readonly property var station: (client.state.stations || []).find(s => s.id === client.state.activeStationId) || ({})
    // Changes whenever the cover might have.
    readonly property string key: !wanted || !station.id ? ""
        : station.SourceType === 1 ? [station.id, client.state.live, client.player.entry, client.player.state].join("/")
        : [station.id, client.state.live, station.nowTitle, station.nowArt].join("/")
    onKeyChanged: {
        const asked = key
        if (!asked) {
            colours = ({})
            return
        }
        client.call("GET", "/v1/art", { station: station.id }, {}, reply => {
            if (asked === root.key)
                root.colours = reply.data ? root.client.artColors(reply.data, Theme.light) : ({})
        })
    }
}
