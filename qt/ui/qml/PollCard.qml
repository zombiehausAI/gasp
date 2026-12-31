import QtQuick
import QtQuick.Controls.Basic

// One poll at a time for the selected station's listeners.
Column {
    id: root
    required property var client
    readonly property var info: client.poll
    readonly property var poll: info.poll || ({})
    readonly property bool running: poll.id !== undefined
    readonly property var played: (client.history.items || [])
    spacing: 8
    width: parent ? parent.width : 0

    function send(body, done) { client.call("POST", "/v1/poll", {}, Object.assign({ station: info.station }, body), done) }
    function name(song) { return song.artist ? song.artist + " - " + song.title : song.title }

    Column {
        visible: root.running
        width: parent.width
        spacing: 6
        PlainText { width: parent.width; wrapMode: Text.Wrap; text: root.poll.question || ""; font.weight: Font.Bold }
        Text { text: (root.poll.totalVotes || 0) + " votes"; color: Theme.dim; font.pixelSize: 11 }
        Repeater {
            model: root.poll.options || []
            delegate: Rectangle {
                id: option
                required property var modelData
                readonly property real share: root.poll.totalVotes ? modelData.votes / root.poll.totalVotes : 0
                width: parent.width
                height: 28
                radius: 6
                color: Theme.input
                Rectangle { width: parent.width * option.share; height: parent.height; radius: 6; color: Theme.accent; opacity: 0.35 }
                PlainText {
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 90
                    elide: Text.ElideRight
                    text: option.modelData.text
                }
                Text {
                    anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    text: Math.round(option.share * 100) + "% (" + option.modelData.votes + ")"
                    color: Theme.muted
                    font.pixelSize: 11
                }
            }
        }
        GButton { objectName: "endPoll"; text: "End Poll"; onClicked: root.send({ end: true }) }
    }

    Column {
        visible: !root.running
        width: parent.width
        spacing: 6
        GField { id: question; objectName: "pollQuestion"; width: parent.width; placeholderText: "Question"; maximumLength: 200 }
        GField { id: first; objectName: "pollFirst"; width: parent.width; placeholderText: "Option 1"; maximumLength: 100 }
        GField { id: second; objectName: "pollSecond"; width: parent.width; placeholderText: "Option 2"; maximumLength: 100 }
        Row {
            spacing: 6
            GButton {
                objectName: "launchPoll"
                primary: true
                text: "Launch"
                enabled: question.text.trim() !== "" && first.text.trim() !== "" && second.text.trim() !== ""
                onClicked: root.send({ start: { question: question.text, options: [first.text, second.text] } },
                                     () => { question.clear(); first.clear(); second.clear() })
            }
            // The song on now against the one before it.
            GButton {
                text: "Track Battle"
                enabled: root.played.length >= 2
                onClicked: root.send({ start: { question: "Which track was better?",
                                                options: [root.name(root.played[0]), root.name(root.played[1])] } })
            }
        }
    }
}
