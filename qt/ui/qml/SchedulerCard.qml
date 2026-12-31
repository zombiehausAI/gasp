import QtQuick

// Things that happen on the selected station by the clock.
Column {
    id: root
    required property var client
    property var info: ({})
    readonly property var actions: ["Play a sound", "Post in the chat", "Switch web theme", "Start a poll"]
    readonly property var hints: ["Airhorn, or one of your sounds", "Message", "dark, light, ...", "Question | first | second"]
    spacing: 8
    width: parent ? parent.width : 0

    function refresh() { client.call("GET", "/v1/schedule", {}, {}, r => info = r) }
    function send(body, done) {
        client.call("POST", "/v1/schedule", {}, body, r => { info = r; if (done) done() })
    }
    function two(n) { return String(n).padStart(2, "0") }
    function timing(e) {
        return e.TriggerType === 0 ? "hourly at :" + two(e.Minute)
             : e.TriggerType === 1 ? "daily at " + two(e.Hour) + ":" + two(e.Minute)
             : "every " + e.IntervalMinutes + " min"
    }
    function wait(s) {
        return s === undefined ? "off" : "in " + (s >= 3600 ? Math.floor(s / 3600) + " h " : "")
               + Math.floor(s % 3600 / 60) + " m " + (s % 60) + " s"
    }

    Component.onCompleted: refresh()
    Timer { running: root.visible && root.client.connected; interval: 1000; repeat: true; onTriggered: root.refresh() }

    GButton {
        primary: root.info.enabled === true
        text: root.info.enabled ? "Armed" : "Standby"
        onClicked: root.send({ enabled: !root.info.enabled })
    }
    Repeater {
        // By count, so that the buttons are not rebuilt under the pointer every second.
        model: (root.info.events || []).length
        delegate: Column {
            id: row
            required property int index
            readonly property var event: (root.info.events || [])[index] || ({})
            width: root.width
            spacing: 2
            PlainText { width: parent.width; elide: Text.ElideRight; text: row.event.Name || ""; font.weight: Font.Bold }
            PlainText {
                width: parent.width
                elide: Text.ElideRight
                color: Theme.muted
                font.pixelSize: 11
                text: (root.actions[row.event.ActionType] || "") + " · " + root.timing(row.event) + " · "
                      + root.wait(row.event.nextSeconds)
            }
            Row {
                spacing: 6
                GButton {
                    primary: row.event.IsEnabled === true
                    text: row.event.IsEnabled ? "On" : "Off"
                    onClicked: root.send({ toggle: row.event.Id, on: !row.event.IsEnabled })
                }
                GButton { text: "⚡ Fire"; onClicked: root.send({ fire: row.event.Id }) }
                GButton { text: "✕"; onClicked: root.send({ remove: row.event.Id }) }
            }
        }
    }

    GField { id: name; objectName: "eventName"; width: parent.width; placeholderText: "Event name"; maximumLength: 100 }
    GCombo {
        id: action
        width: parent.width
        model: root.actions.map((n, i) => ({ id: i, name: n }))
        currentIndex: 0
    }
    GField {
        id: payload
        objectName: "eventPayload"
        width: parent.width
        placeholderText: root.hints[action.currentIndex] || ""
        maximumLength: 500
    }
    GCombo {
        id: trigger
        width: parent.width
        model: [{ id: 0, name: "Every hour" }, { id: 1, name: "Every day" }, { id: 2, name: "Every so many minutes" }]
        currentIndex: 0
    }
    Row {
        spacing: 6
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: ["At minute", "At (hour, minute)", "Minutes"][trigger.currentIndex] || ""
            color: Theme.muted
            font.pixelSize: 11
        }
        GField {
            id: hour
            visible: trigger.currentIndex === 1
            width: 52
            text: "12"
            validator: IntValidator { bottom: 0; top: 23 }
        }
        GField {
            id: minute
            visible: trigger.currentIndex !== 2
            width: 52
            text: "0"
            validator: IntValidator { bottom: 0; top: 59 }
        }
        GField {
            id: interval
            visible: trigger.currentIndex === 2
            width: 64
            text: "30"
            validator: IntValidator { bottom: 1; top: 1440 }
        }
    }
    GButton {
        objectName: "addEvent"
        primary: true
        text: "Add event"
        enabled: name.text.trim() !== "" && payload.text.trim() !== ""
        onClicked: root.send({ add: { Name: name.text, ActionType: action.currentIndex, ActionPayload: payload.text,
                                      TriggerType: trigger.currentIndex, Hour: Number(hour.text),
                                      Minute: Number(minute.text), IntervalMinutes: Number(interval.text) } },
                             () => { name.clear(); payload.clear() })
    }
}
