import QtQuick
import QtQuick.Controls.Basic

// Channel strips: the microphone, and the selected station's own audio.
Column {
    id: root
    required property var client
    readonly property var mic: client.mic
    readonly property var station: (client.state.stations || []).find(s => s.id === client.state.activeStationId)
    spacing: 8
    width: parent ? parent.width : 0

    function send(body) { client.call("POST", "/v1/mic", {}, body) }

    component Label: Text { color: Theme.muted; font.pixelSize: 12 }

    VirtualSinkPanel { width: parent.width; client: root.client }

    Label { text: "Microphone" }
    GCombo {
        width: parent.width
        model: {
            const list = [{ id: "", name: "Default microphone" }]
                .concat((root.client.targets.sources || []).map(s => ({ id: s.id, name: s.name })))
            if (root.mic.device && !list.some(e => e.id === root.mic.device))
                list.push({ id: root.mic.device, name: root.mic.device + " (not connected)" })
            return list
        }
        currentIndex: model.findIndex(e => e.id === (root.mic.device || ""))
        onActivated: root.send({ device: currentValue })
    }
    Label { text: "Mic gain " + gain.value.toFixed(1) + " dB" }
    Slider {
        id: gain
        width: parent.width
        from: -12
        to: 12
        stepSize: 0.5
        onPressedChanged: if (!pressed) root.send({ gain: value })
        Binding on value { when: !gain.pressed; value: root.mic.gain || 0; restoreMode: Binding.RestoreNone }
    }
    GButton {
        text: root.mic.lowCut ? "Low cut 80 Hz on" : "Low cut 80 Hz off"
        onClicked: root.send({ lowCut: !root.mic.lowCut })
    }

    Label { text: "Station audio " + Math.round(volume.value) + "%" }
    Slider {
        id: volume
        width: parent.width
        from: 0
        to: 150
        stepSize: 1
        enabled: root.station !== undefined
        onPressedChanged: if (!pressed) root.client.updateStation(root.station.id, { AppStreamVolume: Math.round(value) })
        Binding on value {
            when: !volume.pressed
            value: root.station ? root.station.AppStreamVolume : 100
            restoreMode: Binding.RestoreNone
        }
    }
}
