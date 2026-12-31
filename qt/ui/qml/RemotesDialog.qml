import QtQuick
import QtQuick.Controls.Basic
import Gasp.Ui

// Daemons on other machines: add, test, and open each in a window of its own.
Popup {
    id: dialog
    property var entries: []
    property string editing
    property string pin
    property string offered // a certificate fingerprint waiting to be trusted
    property string message

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 460
    modal: true
    focus: true
    padding: 16
    background: Rectangle { radius: 16; color: Theme.card; border.color: Theme.cardBorderHover }

    Remotes { id: remotes }
    onOpened: { entries = remotes.list(); edit({}) }

    function edit(entry) {
        editing = entry.Id || ""
        pin = entry.TrustedCertSha256 || ""
        name.text = entry.Name || ""
        address.text = entry.Url || ""
        key.text = entry.Key || ""
        offered = ""
        message = ""
    }
    function current() { return { Id: editing, Name: name.text, Url: address.text, Key: key.text, TrustedCertSha256: pin } }
    function save() {
        const problem = remotes.save(current())
        message = problem || "Saved."
        entries = remotes.list()
        if (!problem)
            editing = remotes.find(name.text.trim()).Id
    }
    function test() {
        message = "Testing…"
        offered = ""
        remotes.test(current(), result => { dialog.message = result.message; dialog.offered = result.fingerprint })
    }

    Column {
        width: parent.width
        spacing: 8
        Text { text: "Remote daemons"; color: Theme.text; font.pixelSize: 15; font.weight: Font.Bold }
        Repeater {
            model: dialog.entries
            delegate: Item {
                id: entry
                required property var modelData
                width: parent.width
                height: 30
                PlainText {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - actions.width - 8
                    elide: Text.ElideRight
                    text: entry.modelData.Name + "  " + entry.modelData.Url
                    color: Theme.text
                    font.pixelSize: 12
                }
                Row {
                    id: actions
                    anchors.right: parent.right
                    spacing: 4
                    GButton { text: "Open"; primary: true; onClicked: remotes.open(entry.modelData.Id) }
                    GButton { text: "Edit"; onClicked: dialog.edit(entry.modelData) }
                    GButton {
                        property bool sure: false
                        flat_: true
                        text: sure ? "Remove?" : "✕"
                        onHoveredChanged: if (!hovered) sure = false
                        onClicked: {
                            if (sure) {
                                remotes.remove(entry.modelData.Id)
                                dialog.entries = remotes.list()
                                dialog.edit({})
                            }
                            sure = !sure
                        }
                    }
                }
            }
        }
        Text { text: dialog.editing ? "Edit connection" : "Add a connection"; color: Theme.muted; font.pixelSize: 12 }
        GField { id: name; width: parent.width; placeholderText: "Name" }
        GField { id: address; width: parent.width; placeholderText: "Address, e.g. https://studio.lan:9697" }
        GField { id: key; width: parent.width; placeholderText: "API key (gaspd key add <name>)"; echoMode: TextInput.Password }
        Text {
            visible: /^(http:\/\/)?(?!localhost|127\.)[^\/]+/.test(address.text) && !address.text.startsWith("https://")
            width: parent.width
            wrapMode: Text.WordWrap
            text: "⚠ Without https the API key crosses the network unencrypted."
            color: Theme.yellow
            font.pixelSize: 11
        }
        PlainText { width: parent.width; wrapMode: Text.WordWrap; text: dialog.message; color: Theme.muted; font.pixelSize: 12 }
        PlainText {
            visible: dialog.offered !== ""
            width: parent.width
            wrapMode: Text.WrapAnywhere
            text: dialog.offered
            color: Theme.text
            font.pixelSize: 11
            font.family: "monospace"
        }
        GButton {
            visible: dialog.offered !== ""
            text: "Trust this certificate"
            onClicked: { dialog.pin = dialog.offered; dialog.offered = ""; dialog.save(); dialog.test() }
        }
        Row {
            anchors.right: parent.right
            spacing: 6
            GButton { text: "Close"; onClicked: dialog.close() }
            GButton { text: "New"; onClicked: dialog.edit({}) }
            GButton { text: "Test"; onClicked: dialog.test() }
            GButton { primary: true; text: "Save"; onClicked: dialog.save() }
        }
    }
}
