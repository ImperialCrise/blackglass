import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T

import StreamingPreferences 1.0

// Switch bound to a boolean Moonlight preference, saved right away.
T.AbstractButton {
    id: control

    property string pref
    property bool inverted: false
    // Something to check before changing: receives what to do once it is fine
    property var guard: null
    property string hint
    property bool on: StreamingPreferences[pref] !== inverted

    Layout.fillWidth: true
    implicitHeight: Math.max(56, texts.implicitHeight + 24)
    implicitWidth: 400
    hoverEnabled: true
    activeFocusOnTab: true
    opacity: enabled ? 1 : 0.45
    Accessible.role: Accessible.CheckBox
    Accessible.checked: on

    function change() {
        StreamingPreferences[pref] = !StreamingPreferences[pref]
        StreamingPreferences.save()
    }

    onClicked: guard ? guard(change) : change()
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()

    background: Rectangle {
        color: "transparent"
        radius: 8
        border.width: control.visualFocus ? 2 : 0
        border.color: Theme.lit
        Rectangle {
            width: parent.width
            height: 1
            anchors.bottom: parent.bottom
            color: Theme.raised
        }
    }

    contentItem: Item {
        Column {
            id: texts
            anchors.left: parent.left
            anchors.right: track.left
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            spacing: 3
            Text {
                textFormat: Text.PlainText
                width: parent.width
                text: control.text
                color: Theme.text
                font.pixelSize: 15
                wrapMode: Text.Wrap
            }
            Text {
                textFormat: Text.PlainText
                width: parent.width
                visible: text !== ""
                text: control.hint
                color: Theme.muted
                font.pixelSize: 13
                wrapMode: Text.Wrap
            }
        }

        Rectangle {
            id: track
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: 42
            height: 24
            radius: 12
            color: control.on ? Theme.lit : Theme.line
            Behavior on color { ColorAnimation { duration: 140 } }
            Rectangle {
                width: 18
                height: 18
                radius: 9
                y: 3
                x: control.on ? 21 : 3
                color: control.on ? Theme.ink : Theme.muted
                Behavior on x { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
            }
        }
    }
}
