import QtQuick
import QtQuick.Controls.Basic

// Live chat of the selected station, with the moderation tools.
Column {
    id: root
    required property var client
    readonly property var info: client.chat
    spacing: 8
    width: parent ? parent.width : 0

    function send(body, done) { client.call("POST", "/v1/chat", {}, Object.assign({ station: info.station }, body), done) }
    function time(iso) { return Qt.formatTime(new Date(iso), "h:mm AP") }
    function sendInput() {
        const text = input.text.trim()
        if (text)
            send({ send: text }, () => input.clear())
    }

    Row {
        spacing: 6
        GButton {
            objectName: "chatEnabled"
            primary: root.info.enabled === true
            text: root.info.enabled ? "ACTIVE" : "PAUSED"
            onClicked: root.client.updateStation(root.info.station, { EnableChat: !root.info.enabled })
        }
        GButton { text: "Clear Chat"; onClicked: root.send({ clear: true }) }
        GButton {
            id: moderation
            checkable: true
            text: "Blocked (" + ((root.info.blacklist || []).length + (root.info.bans || []).length) + ")"
        }
    }

    Column {
        visible: moderation.checked
        width: parent.width
        spacing: 4
        GField {
            width: parent.width
            placeholderText: "Block a nickname, then Enter"
            maximumLength: 32
            onAccepted: { root.send({ block: text }); clear() }
        }
        Flow {
            width: parent.width
            spacing: 4
            Repeater {
                model: root.info.blacklist || []
                delegate: GButton {
                    required property string modelData
                    text: modelData.replace(/[<>&]/g, "") + "  ✕"
                    onClicked: root.send({ unblock: modelData })
                }
            }
        }
        Repeater {
            model: root.info.bans || []
            delegate: Item {
                id: ban
                required property var modelData
                width: parent.width
                height: 28
                PlainText {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - unban.width - 8
                    elide: Text.ElideRight
                    text: "Banned: " + ban.modelData.Nickname
                }
                GButton { id: unban; anchors.right: parent.right; text: "Unban"; onClicked: root.send({ unban: ban.modelData.UserId }) }
            }
        }
    }

    ListView {
        id: list
        objectName: "chatMessages"
        width: parent.width
        height: 260
        clip: true
        spacing: 6
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        model: root.info.messages || []
        onCountChanged: positionViewAtEnd()
        onModelChanged: Qt.callLater(positionViewAtEnd)
        delegate: Column {
            id: message
            required property var modelData
            width: ListView.view.width - 10
            spacing: 2
            Item {
                width: parent.width
                height: 20
                Row {
                    spacing: 6
                    anchors.verticalCenter: parent.verticalCenter
                    PlainText { text: message.modelData.sender; color: message.modelData.color; font.weight: Font.Bold }
                    PlainText { visible: message.modelData.isHost; text: "DJ"; color: Theme.onAir; font.pixelSize: 10 }
                    PlainText { text: root.time(message.modelData.timestamp); color: Theme.dim; font.pixelSize: 10 }
                }
                Row {
                    anchors.right: parent.right
                    GButton {
                        visible: !message.modelData.isHost
                        flat_: true
                        text: "✏"
                        onClicked: { renaming.message = message.modelData.id; renaming.who = message.modelData.sender }
                    }
                    GButton {
                        visible: !message.modelData.isHost
                        flat_: true
                        text: "Ban"
                        onClicked: root.send({ ban: message.modelData.id })
                    }
                    GButton { flat_: true; text: "✕"; onClicked: root.send({ "delete": message.modelData.id }) }
                }
            }
            PlainText { width: parent.width; wrapMode: Text.Wrap; text: message.modelData.text }
        }
    }

    // Give a listener another nickname.
    Row {
        id: renaming
        property string message
        property string who
        visible: message !== ""
        width: parent.width
        spacing: 6
        GField {
            width: parent.width - dismiss.width - 6
            placeholderText: "New nickname for " + renaming.who.replace(/[<>&]/g, "") + ", then Enter"
            maximumLength: 32
            onAccepted: { root.send({ assign: renaming.message, name: text }, () => renaming.message = ""); clear() }
        }
        GButton { id: dismiss; flat_: true; text: "✕"; onClicked: renaming.message = "" }
    }

    Row {
        width: parent.width
        spacing: 6
        GField {
            id: input
            objectName: "chatInput"
            width: parent.width - sendButton.width - emojiButton.width - 12
            placeholderText: "Message as " + (root.client.profile.HostName || "DJ")
            maximumLength: 300
            onAccepted: root.sendInput()
        }
        GButton {
            id: emojiButton
            objectName: "emoji"
            text: "😊"
            onClicked: picker.open()
            Popup {
                id: picker
                focus: true
                y: -height - 4
                x: emojiButton.width - width
                padding: 8
                background: Rectangle { radius: 10; color: Theme.card; border.color: Theme.cardBorderHover }
                Grid {
                    columns: 8
                    Repeater {
                        model: ["😮", "😊", "😀", "😉", "😛", "😎", "😢", "😭", "😆", "😐", "❤️", "💔", "🔥", "👍", "👎", "👏",
                                "🎉", "🎵", "📻", "🚀", "💯", "💀", "⭐", "👀", "✨", "👋", "😍", "🤔", "🥳", "🤘", "🍻", "⚡"]
                        delegate: GButton {
                            required property string modelData
                            flat_: true
                            text: modelData
                            onClicked: { input.insert(input.cursorPosition, modelData); picker.close(); input.forceActiveFocus() }
                        }
                    }
                }
            }
        }
        GButton { id: sendButton; text: "Send"; onClicked: root.sendInput() }
    }
}
