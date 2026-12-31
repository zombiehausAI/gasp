import QtQuick
import QtQuick.Controls.Basic

ComboBox {
    id: control
    textRole: "name"
    valueRole: "id"
    font.pixelSize: 13
    leftPadding: 14
    implicitHeight: 38
    contentItem: Text {
        text: control.displayText
        font: control.font
        color: Theme.text
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        radius: 10
        color: Theme.input
        border.color: control.activeFocus ? Theme.accent : Theme.cardBorder
    }
    delegate: ItemDelegate {
        required property var modelData
        required property int index
        width: control.width
        highlighted: control.highlightedIndex === index
        contentItem: Text { text: modelData.name; color: Theme.text; font: control.font; elide: Text.ElideRight }
        background: Rectangle { color: highlighted ? Theme.cardBorder : Theme.card }
    }
    popup: Popup {
        y: control.height + 2
        width: control.width
        implicitHeight: Math.min(contentItem.implicitHeight + 2, 280)
        padding: 1
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: control.delegateModel
            currentIndex: control.highlightedIndex
        }
        background: Rectangle { color: Theme.card; border.color: Theme.cardBorderHover; radius: 6 }
    }
}
