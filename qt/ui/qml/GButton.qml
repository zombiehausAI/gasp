import QtQuick
import QtQuick.Controls.Basic

Button {
    id: control
    property bool primary: false
    property bool flat_: false
    padding: flat_ ? 4 : 9
    leftPadding: flat_ ? 6 : 16
    rightPadding: leftPadding
    font.pixelSize: 12
    font.weight: Font.DemiBold
    contentItem: Text {
        text: control.text
        font: control.font
        color: control.primary ? "#ffffff" : control.flat_ && !control.hovered ? Theme.muted : Theme.text
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        radius: control.flat_ ? 6 : 10
        color: control.primary ? (control.hovered ? "#ff4757" : Theme.onAir)
             : control.flat_ ? (control.hovered ? Theme.hover : "transparent") : Theme.pill
        border.width: control.flat_ || control.primary ? 0 : 1
        border.color: control.hovered ? Theme.accent : Theme.cardBorder
        opacity: control.enabled ? 1 : 0.5
    }
}
