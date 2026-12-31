import QtQuick
import QtQuick.Controls.Basic

// How many columns the console has, how wide they are and what they are called.
Popup {
    id: menu
    required property var board
    readonly property int count: board.columns.length
    readonly property var presets: [["Studio", "Studio"], ["Equal", "Equal"], ["WideLeft", "Wide left"],
                                    ["WideRight", "Wide right"], ["CenterStage", "Centre stage"], ["Custom", "Custom"]]
    focus: true
    padding: 12
    width: 340
    background: Rectangle { radius: 12; color: Theme.card; border.color: Theme.cardBorderHover }

    Column {
        width: parent.width
        spacing: 8
        Row {
            spacing: 6
            GButton { objectName: "fewerColumns"; text: "−"; enabled: menu.count > 2; onClicked: menu.board.setColumnCount(menu.count - 1) }
            Text { anchors.verticalCenter: parent.verticalCenter; text: menu.count + " columns"; color: Theme.text; font.pixelSize: 13 }
            GButton { objectName: "moreColumns"; text: "+"; enabled: menu.count < 6; onClicked: menu.board.setColumnCount(menu.count + 1) }
        }
        Flow {
            width: parent.width
            spacing: 6
            visible: menu.count === 3
            Repeater {
                model: menu.presets
                delegate: GButton {
                    required property var modelData
                    primary: (menu.board.options.mode || "Studio") === modelData[0]
                    text: modelData[1]
                    onClicked: menu.board.setOption("mode", modelData[0])
                }
            }
        }
        Repeater {
            model: menu.count === 3 && menu.board.options.mode === "Custom" ? [["left", "Left width"], ["right", "Right width"]] : []
            delegate: ParamSlider {
                required property var modelData
                label: modelData[1]
                unit: " px"
                from: 240
                to: 600
                step: 10
                decimals: 0
                value: menu.board.options[modelData[0]] || (modelData[0] === "left" ? 310 : 340)
                onEdited: v => menu.board.setOption(modelData[0], v)
            }
        }
    }
}
