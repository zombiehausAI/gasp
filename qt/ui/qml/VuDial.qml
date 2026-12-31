import QtQuick
import QtQuick.Shapes

Item {
    id: dial
    property double level: 0
    property string label
    width: 120
    height: 100

    component Arc: ShapePath {
        property double from
        property double sweep
        fillColor: "transparent"
        strokeWidth: 4
        capStyle: ShapePath.FlatCap
        PathAngleArc { centerX: 60; centerY: 76; radiusX: 52; radiusY: 52; startAngle: from; sweepAngle: sweep }
    }

    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        Arc { strokeColor: "#2a2e38"; from: 225; sweep: 90 }
        Arc { strokeColor: Theme.green; from: 225; sweep: 52 }
        Arc { strokeColor: Theme.yellow; from: 279; sweep: 18 }
        Arc { strokeColor: Theme.red; from: 299; sweep: 16 }
    }
    Rectangle {
        x: 59
        y: 16
        width: 2
        height: 60
        color: Theme.needle
        transformOrigin: Item.Bottom
        rotation: dial.level <= 0.002 ? -45 : -45 + Math.pow(Math.min(1, dial.level), 0.52) * 85
        Behavior on rotation { NumberAnimation { duration: 80; easing.type: Easing.OutCubic } }
    }
    Rectangle { x: 54; y: 70; width: 12; height: 12; radius: 6; color: "#3a3f4b" }
    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        text: dial.label
        color: Theme.muted
        font.pixelSize: 10
    }
}
