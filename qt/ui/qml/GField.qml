import QtQuick
import QtQuick.Controls.Basic

TextField {
    color: Theme.text
    placeholderTextColor: Theme.dim
    font.pixelSize: 13
    leftPadding: 14
    rightPadding: 14
    topPadding: 10
    bottomPadding: 10
    selectByMouse: true
    background: Rectangle {
        radius: 10
        color: Theme.input
        border.color: parent.activeFocus ? Theme.accent : Theme.cardBorder
    }
}
