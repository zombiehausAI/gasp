import QtQuick
import QtQuick.Controls.Basic

// The DJ mixer and equaliser. Every value lives in the daemon.
Column {
    id: root
    required property var client
    readonly property var eq: client.eq
    readonly property bool tenBand: eq.Is10BandMode === true
    spacing: 8
    width: parent ? parent.width : 0

    function set(key, value) { client.call("PATCH", "/v1/eq", {}, { [key]: value }) }

    component Heading: Text { color: Theme.muted; font.pixelSize: 11; font.weight: Font.Bold }

    Row {
        spacing: 6
        GButton { text: "3-Band"; primary: !root.tenBand; onClicked: root.set("Is10BandMode", false) }
        GButton { text: "10-Band"; primary: root.tenBand; onClicked: root.set("Is10BandMode", true) }
    }
    GCombo {
        width: parent.width
        model: (root.eq.presets || []).map(n => ({ id: n, name: n }))
        currentIndex: (root.eq.presets || []).indexOf(root.eq.ActivePreset)
        onActivated: root.set("preset", currentValue)
    }
    Row {
        spacing: 6
        GButton { text: root.eq.EqBypass ? "EQ bypassed" : "EQ on"; onClicked: root.set("EqBypass", !root.eq.EqBypass) }
        GButton {
            text: root.eq.SoftLimiterEnabled ? "Limiter on" : "Limiter off"
            onClicked: root.set("SoftLimiterEnabled", !root.eq.SoftLimiterEnabled)
        }
    }

    // Frequency response, 20 Hz to 20 kHz, ±12 dB.
    Rectangle {
        width: parent.width
        height: 80
        radius: 8
        color: Theme.panel
        Canvas {
            id: graph
            anchors.fill: parent
            anchors.margins: 4
            property var points: root.eq.curve || []
            onPointsChanged: requestPaint()
            onWidthChanged: requestPaint()
            onPaint: {
                const c = getContext("2d")
                c.reset()
                c.strokeStyle = Theme.cardBorder
                c.beginPath()
                c.moveTo(0, height / 2)
                c.lineTo(width, height / 2)
                c.stroke()
                c.strokeStyle = Theme.accent
                c.lineWidth = 2
                c.beginPath()
                points.forEach((db, i) => {
                    const x = width * i / (points.length - 1)
                    const y = height / 2 - Math.max(-12, Math.min(12, db)) / 12 * height / 2
                    i ? c.lineTo(x, y) : c.moveTo(x, y)
                })
                c.stroke()
            }
        }
    }

    Column {
        visible: !root.tenBand
        width: parent.width
        spacing: 4
        Repeater {
            model: ["High", "Mid", "Low"]
            delegate: Row {
                id: band
                required property string modelData
                width: parent.width
                spacing: 6
                ParamSlider {
                    width: parent.width - kill.width - 6
                    label: band.modelData
                    unit: " dB"
                    from: -26
                    to: 6
                    step: 0.5
                    value: root.eq[band.modelData + "GainDb"] || 0
                    onEdited: v => root.set(band.modelData + "GainDb", v)
                }
                GButton {
                    id: kill
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Kill"
                    primary: root.eq[band.modelData + "Kill"] === true
                    onClicked: root.set(band.modelData + "Kill", !root.eq[band.modelData + "Kill"])
                }
            }
        }
        ParamSlider {
            label: "Colour filter (left: low-pass, right: high-pass)"
            from: -100
            to: 100
            step: 2
            decimals: 0
            value: root.eq.ColorFilterKnob || 0
            onEdited: v => root.set("ColorFilterKnob", v)
        }
        GButton { text: "Reset filter"; onClicked: root.set("ColorFilterKnob", 0) }
    }

    Column {
        visible: root.tenBand
        width: parent.width
        spacing: 4
        Row {
            width: parent.width
            Repeater {
                model: ["31", "63", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"]
                delegate: Column {
                    id: fader
                    required property string modelData
                    required property int index
                    width: root.width / 10
                    function send() {
                        const bands = Array.from(root.eq.Bands10Db)
                        bands[index] = Math.round(vertical.value * 2) / 2
                        root.set("Bands10Db", bands)
                    }
                    Slider {
                        id: vertical
                        orientation: Qt.Vertical
                        anchors.horizontalCenter: parent.horizontalCenter
                        height: 120
                        from: -12
                        to: 12
                        stepSize: 0.5
                        padding: 0
                        handle.implicitWidth: 16
                        handle.implicitHeight: 16
                        onPressedChanged: if (!pressed) fader.send()
                        Binding on value {
                            when: !vertical.pressed
                            value: (root.eq.Bands10Db || [])[fader.index] || 0
                            restoreMode: Binding.RestoreNone
                        }
                    }
                    Text { anchors.horizontalCenter: parent.horizontalCenter; text: fader.modelData; color: Theme.dim; font.pixelSize: 9 }
                }
            }
        }
        GButton { text: "Reset flat"; onClicked: root.set("preset", "Flat / Bypass") }
    }

    Heading { text: "MUSIC" }
    GButton { text: root.eq.MusicMuted ? "Muted" : "Mute"; primary: root.eq.MusicMuted === true; onClicked: root.set("MusicMuted", !root.eq.MusicMuted) }
    ParamSlider { label: "Trim"; unit: " dB"; from: -12; to: 12; step: 0.5; value: root.eq.MusicTrimDb || 0; onEdited: v => root.set("MusicTrimDb", v) }
    ParamSlider { label: "Pan"; from: -1; to: 1; step: 0.05; decimals: 2; value: root.eq.MusicPan || 0; onEdited: v => root.set("MusicPan", v) }
    ParamSlider { label: "Stereo width"; unit: "x"; from: 0; to: 2; step: 0.05; decimals: 2; value: root.eq.MusicStereoWidth ?? 1; onEdited: v => root.set("MusicStereoWidth", v) }

    Heading { text: "MASTER" }
    ParamSlider { label: "Gain"; unit: " dB"; from: -12; to: 6; step: 0.5; value: root.eq.MasterGainDb || 0; onEdited: v => root.set("MasterGainDb", v) }
    ParamSlider { label: "Balance"; from: -1; to: 1; step: 0.05; decimals: 2; value: root.eq.MasterBalance || 0; onEdited: v => root.set("MasterBalance", v) }
}
