import QtQuick
import QtQuick.Layouts

import StreamingPreferences 1.0

// Choice bound to a Moonlight preference. Without `pref`, handle `value` and `picked` yourself.
Item {
    id: root

    property string text
    property string hint
    property string pref
    property alias options: segments.options
    property alias value: segments.value
    property alias padding: segments.padding
    signal picked(var value)

    Layout.fillWidth: true
    implicitWidth: 400
    implicitHeight: wide ? Math.max(62, texts.implicitHeight + 24) : texts.implicitHeight + segments.implicitHeight + 36
    readonly property bool wide: width - segments.implicitWidth > 230

    Column {
        id: texts
        width: root.wide ? root.width - segments.implicitWidth - 24 : root.width
        y: root.wide ? (root.height - height) / 2 : 12
        spacing: 3
        Text {
            textFormat: Text.PlainText
            width: parent.width
            text: root.text
            color: Theme.text
            font.pixelSize: 15
            wrapMode: Text.Wrap
        }
        Text {
            textFormat: Text.PlainText
            width: parent.width
            visible: text !== ""
            text: root.hint
            color: Theme.muted
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }
    }

    Segmented {
        id: segments
        x: root.wide ? root.width - width : 0
        y: root.wide ? (root.height - height) / 2 : texts.y + texts.height + 10
        value: root.pref !== "" ? StreamingPreferences[root.pref] : undefined
        onPicked: function(value) {
            if (root.pref !== "") {
                StreamingPreferences[root.pref] = value
                StreamingPreferences.save()
            }
            root.picked(value)
        }
    }

    Rectangle {
        width: parent.width
        height: 1
        anchors.bottom: parent.bottom
        color: Theme.raised
    }
}
