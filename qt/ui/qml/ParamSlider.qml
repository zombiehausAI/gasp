import QtQuick
import QtQuick.Controls.Basic

// A labelled setting that the daemon owns: it follows the daemon except while being dragged,
// and reports changes as it moves, at a rate the daemon can comfortably save.
Item {
    id: root
    property string label
    property string unit
    property string endText // shown instead of the value
    property double from: 0
    property double to: 1
    property double step: 0.1
    property double value: 0
    property int decimals: 1
    signal edited(double value)
    implicitHeight: 40
    width: parent ? parent.width : 0

    function send() { root.edited(Math.round(slider.value / root.step) * root.step) }

    Text { text: root.label; color: Theme.muted; font.pixelSize: 11 }
    Text {
        anchors.right: parent.right
        text: root.endText || slider.value.toFixed(root.decimals) + root.unit
        color: Theme.text
        font.pixelSize: 11
        font.family: "monospace"
    }
    Slider {
        id: slider
        y: 14
        width: parent.width
        from: root.from
        to: root.to
        stepSize: root.step
        onMoved: if (!throttle.running) throttle.start()
        onPressedChanged: if (!pressed) { throttle.stop(); root.send() }
        Binding on value { when: !slider.pressed; value: root.value; restoreMode: Binding.RestoreNone }
    }
    Timer { id: throttle; interval: 120; onTriggered: root.send() }
}
