import QtQuick

// The broadcast processor: level control, three bands and a limiter on the way out.
Column {
    id: root
    required property var client
    readonly property var p: client.processor
    spacing: 8
    width: parent ? parent.width : 0

    function set(key, value) { client.call("PATCH", "/v1/processor", {}, { [key]: value }) }

    GButton {
        objectName: "processorOn"
        text: root.p.enabled ? "Active" : "Bypassed"
        primary: root.p.enabled === true
        onClicked: root.set("enabled", !root.p.enabled)
    }
    GCombo {
        width: parent.width
        model: [{ id: "WarmFmRadio", name: "Warm FM radio" }, { id: "ClubPunchBass", name: "Club punch bass" },
                { id: "CrispTalkRadio", name: "Crisp talk radio" }, { id: "LateNightSmooth", name: "Late night smooth" },
                { id: "PristineDigital", name: "Pristine digital" }]
        currentIndex: model.findIndex(e => e.id === root.p.preset)
        onActivated: root.set("preset", currentValue)
    }
    Repeater {
        model: ["Limiter", "Low", "Mid", "High"]
        delegate: Row {
            id: meter
            required property string modelData
            required property int index
            readonly property double db: (root.client.reduction || [])[index] || 0
            spacing: 8
            Text { width: 44; text: meter.modelData; color: Theme.muted; font.pixelSize: 11 }
            Rectangle {
                width: root.width - 112
                height: 8
                radius: 4
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.sunken
                Rectangle { width: parent.width * Math.min(1, -meter.db / 12); height: parent.height; radius: 4; color: Theme.yellow }
            }
            Text { width: 44; horizontalAlignment: Text.AlignRight; text: meter.db.toFixed(1); color: Theme.muted; font.pixelSize: 10; font.family: "monospace" }
        }
    }
    ParamSlider { label: "Drive"; unit: " dB"; from: -6; to: 10; step: 0.5; value: root.p.drive || 0; onEdited: v => root.set("drive", v) }
    ParamSlider { label: "Target"; unit: " LUFS"; from: -22; to: -10; step: 1; decimals: 0; value: root.p.target ?? -14; onEdited: v => root.set("target", v) }
    ParamSlider { label: "Ceiling"; unit: " dB"; from: -3; to: -0.1; step: 0.1; value: root.p.ceiling ?? -0.5; onEdited: v => root.set("ceiling", v) }
    ParamSlider { label: "Stereo width"; unit: "x"; from: 0.5; to: 1.8; step: 0.05; decimals: 2; value: root.p.width ?? 1; onEdited: v => root.set("width", v) }
}
