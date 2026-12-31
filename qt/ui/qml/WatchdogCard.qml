import QtQuick

// Notices silence on air and does something about it.
Column {
    id: root
    required property var client
    property var info: ({})
    readonly property bool armed: info.Enabled === true
    spacing: 8
    width: parent ? parent.width : 0

    function refresh() { client.call("GET", "/v1/watchdog", {}, {}, r => info = r) }
    function send(body) { client.call("POST", "/v1/watchdog", {}, body, r => info = r) }

    Component.onCompleted: refresh()
    Timer { running: root.visible && root.client.connected; interval: 1000; repeat: true; onTriggered: root.refresh() }

    Text {
        text: root.info.silent ? "⚠ Dead air: recovering" : root.armed
              ? "✓ Armed · acts after " + Math.max(0, root.info.SilenceSeconds - root.info.quiet) + " s of silence"
              : "Standby"
        color: root.info.silent ? Theme.accent : root.armed ? Theme.text : Theme.dim
        font.pixelSize: 12
        font.weight: Font.Bold
    }
    Text { text: (root.info.incidents || 0) + " incidents"; color: Theme.muted; font.pixelSize: 11 }
    Row {
        spacing: 6
        GButton {
            objectName: "armWatchdog"
            primary: root.armed
            text: root.armed ? "Armed" : "Disarmed"
            onClicked: root.send({ Enabled: !root.armed })
        }
        GButton { text: "Reset"; onClicked: root.send({ reset: true }) }
    }
    ParamSlider {
        label: "Silence before acting"
        unit: " s"
        from: 3
        to: 30
        step: 1
        decimals: 0
        value: root.info.SilenceSeconds ?? 10
        onEdited: v => root.send({ SilenceSeconds: v })
    }
    Text { text: "Sound to play"; color: Theme.muted; font.pixelSize: 11 }
    GCombo {
        width: parent.width
        model: (root.client.soundboard.builtin || []).map(n => ({ id: n, name: n }))
        currentIndex: model.findIndex(e => e.id === root.info.FallbackSound)
        onActivated: root.send({ FallbackSound: currentValue })
    }
    GButton {
        primary: root.info.AutoPlayBackup === true
        text: root.info.AutoPlayBackup ? "Restart a stopped player: on" : "Restart a stopped player: off"
        onClicked: root.send({ AutoPlayBackup: !root.info.AutoPlayBackup })
    }
}
