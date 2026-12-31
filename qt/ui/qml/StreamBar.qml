import QtQuick

Row {
    id: bar
    property double level: 0
    property string label
    spacing: 8
    Text { text: bar.label; width: 22; color: Theme.muted; font.pixelSize: 11 }
    Rectangle {
        width: bar.width - 102
        height: 10
        radius: 5
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.sunken
        Rectangle {
            width: parent.width * Math.pow(Math.min(1, bar.level), 0.65)
            height: parent.height
            radius: 5
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0.0; color: Theme.green }
                GradientStop { position: 0.65; color: Theme.green }
                GradientStop { position: 0.82; color: Theme.yellow }
                GradientStop { position: 1.0; color: Theme.red }
            }
            Behavior on width { NumberAnimation { duration: 50 } }
        }
    }
    Text {
        width: 56
        horizontalAlignment: Text.AlignRight
        text: bar.level <= 0.0005 ? "-inf dB" : Math.max(-60, 20 * Math.log10(bar.level)).toFixed(1) + " dB"
        color: Theme.muted
        font.pixelSize: 10
        font.family: "monospace"
    }
}
