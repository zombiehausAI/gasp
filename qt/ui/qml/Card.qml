import QtQuick

// Card frame: header (the drag handle), collapse button and body.
Rectangle {
    id: card
    property string cardId
    property string title
    property bool collapsed: false
    property bool dragged: false
    default property alias content: body.data
    readonly property int pad: collapsed ? 10 : 20

    signal collapseToggled()
    signal removeRequested()
    signal dragStarted(point at)
    signal dragMoved(point at)
    signal dragFinished()

    implicitHeight: pad * 2 + head.height + (collapsed ? 0 : 16 + body.childrenRect.height)
    radius: 16
    color: Theme.card
    border.color: dragged ? Theme.onAir : hover.hovered ? Theme.cardBorderHover : Theme.cardBorder
    opacity: dragged ? 0.95 : 1
    scale: dragged ? 1.02 : 1
    clip: true
    Behavior on scale { NumberAnimation { duration: 120 } }

    HoverHandler { id: hover }

    Item {
        id: head
        x: 18
        y: card.pad
        width: card.width - 36
        height: 24

        MouseArea {
            objectName: "handle-" + card.cardId
            anchors.fill: parent
            preventStealing: true
            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
            property point start
            property bool moving: false
            function at(mouse) { return mapToItem(card.parent, mouse.x, mouse.y) }
            onPressed: mouse => { start = Qt.point(mouse.x, mouse.y); moving = false }
            onPositionChanged: mouse => {
                if (!moving && Math.abs(mouse.x - start.x) + Math.abs(mouse.y - start.y) > 3) {
                    moving = true
                    card.dragStarted(mapToItem(card.parent, start.x, start.y))
                }
                if (moving)
                    card.dragMoved(at(mouse))
            }
            onReleased: if (moving) { moving = false; card.dragFinished() }
            onCanceled: if (moving) { moving = false; card.dragFinished() }
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 64
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 10
            elide: Text.ElideRight
            text: card.title
            color: Theme.text
            font.pixelSize: 15
            font.weight: Font.DemiBold
        }
        Row {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            GButton {
                flat_: true
                text: card.collapsed ? "+" : "−"
                onClicked: card.collapseToggled()
            }
            GButton {
                flat_: true
                text: "✕"
                onClicked: card.removeRequested()
            }
        }
    }

    Item {
        id: body
        x: 20
        y: card.pad + head.height + 16
        width: card.width - 40
        height: childrenRect.height
        visible: !card.collapsed
    }
}
