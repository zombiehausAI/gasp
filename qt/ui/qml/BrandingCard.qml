import QtQuick
import QtQuick.Controls.Basic

// The listener page's wording and the theme it shares with the console.
Column {
    id: root
    required property var client
    property var themes: []
    property string directory
    spacing: 8
    width: parent ? parent.width : 0

    function reload() {
        client.call("GET", "/v1/themes", {}, {}, reply => { root.themes = reply.themes; root.directory = reply.directory })
    }
    Component.onCompleted: reload()
    Connections {
        target: root.client
        function onConnectedChanged() { if (root.client.connected) root.reload() }
    }

    SettingsCard {
        client: root.client
        fields: [["StationName", "Station name"], ["PageTitle", "Page title"], ["ShowTitle", "Show title"],
                 ["HostName", "Host name"], ["StationTagline", "Tagline"], ["GenreTag", "Genre"],
                 ["AccentColor", "Accent colour (#rrggbb)"]]
    }
    Text { text: "Theme"; color: Theme.muted; font.pixelSize: 12 }
    Flow {
        width: parent.width
        spacing: 6
        Repeater {
            model: root.themes
            delegate: GButton {
                required property var modelData
                objectName: "theme-" + modelData.id
                primary: root.client.profile.WebTheme === modelData.id
                text: modelData.icon + " " + modelData.name.replace(/[<>]/g, "") + (modelData.custom ? " (User)" : "")
                // Picking a theme takes its accent too, as in 1.x.
                onClicked: root.client.saveProfile({ WebTheme: modelData.id, AccentColor: modelData.accentColor || "#ef4444" })
            }
        }
    }
    CheckBox {
        id: sync
        objectName: "syncTheme"
        text: "Use this theme for the console" // without it the box is centred
        checked: root.client.profile.SyncConsoleThemeWithWeb !== false
        onToggled: root.client.saveProfile({ SyncConsoleThemeWithWeb: checked })
        contentItem: Text {
            leftPadding: sync.indicator.width + 6
            verticalAlignment: Text.AlignVCenter
            text: sync.text
            color: Theme.muted
            font.pixelSize: 12
        }
    }
    CheckBox {
        id: dynamic
        objectName: "dynamicTheme"
        width: parent.width
        text: "Take colours from the album art (console and web player)"
        checked: root.client.profile.EnableDynamicBackdrop === true
        onToggled: root.client.saveProfile({ EnableDynamicBackdrop: checked })
        contentItem: Text {
            leftPadding: dynamic.indicator.width + 6
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.WordWrap
            text: dynamic.text
            color: Theme.muted
            font.pixelSize: 12
        }
    }
    Row {
        spacing: 6
        GButton { text: "Refresh themes"; onClicked: root.reload() }
    }
    PlainText {
        width: parent.width
        wrapMode: Text.WrapAnywhere
        text: "Your own themes: " + root.directory
        color: Theme.dim
        font.pixelSize: 11
    }
}
