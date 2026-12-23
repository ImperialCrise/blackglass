import QtQuick

import Updater 1.0

// Quiet reminder in the title bar: a new version waits, or is on its way
PillButton {
    id: pill

    readonly property bool loading: Updater.state === Updater.Downloading

    glyph: loading ? "" : "update"
    text: loading ? Math.floor(Updater.progress * 100) + " %"
        : Updater.state === Updater.Unpacking ? qsTr("Verifying…")
        : Updater.state === Updater.Ready ? qsTr("Restart to update") : qsTr("Update")
    implicitWidth: Math.max(contentItem.children[0].implicitWidth + 32, 84)

    background: Rectangle {
        id: glass
        radius: height / 2
        color: pill.hovered ? Qt.lighter(Theme.litDeep, 1.3) : Theme.litDeep
        border.color: Qt.alpha(Theme.lit, pill.visualFocus ? 1 : 0.45)
        border.width: pill.visualFocus ? 2 : 1
        Behavior on color { ColorAnimation { duration: 140 } }
        // Fills up while it downloads
        Item {
            x: 3
            y: 3
            height: parent.height - 6
            width: (parent.width - 6) * Updater.progress
            visible: pill.loading
            clip: true
            Rectangle { width: glass.width - 6; height: parent.height; radius: height / 2; color: Qt.alpha(Theme.lit, 0.25) }
        }
    }
}
