import QtQuick
import QtQuick.Templates as T

T.AbstractButton {
    id: control

    // "primary" fills the button with `tone`, "quiet" only keeps the outline.
    property bool primary: false
    property color tone: Theme.lit
    property real textSize: primary ? 16 : 14
    // Icon before the text, or alone when there is no text
    property string glyph

    implicitWidth: glyph !== "" && text === "" ? implicitHeight
                 : Math.max(label.implicitWidth + (glyph !== "" ? 26 : 0) + (primary ? 60 : 32), primary ? 190 : 0)
    implicitHeight: primary ? 52 : 36
    hoverEnabled: true
    activeFocusOnTab: true
    opacity: enabled ? 1 : 0.45

    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()

    contentItem: Item {
        Row {
            anchors.centerIn: parent
            spacing: 8
            Glyph {
                visible: control.glyph !== ""
                anchors.verticalCenter: parent.verticalCenter
                name: control.glyph
                size: control.primary ? 20 : 18
                thickness: control.primary ? 2.2 : name === "more" ? 2.8 : 1.8
                color: label.color
            }
            Text {
                textFormat: Text.PlainText
                id: label
                anchors.verticalCenter: parent.verticalCenter
                visible: text !== ""
                width: Math.min(implicitWidth, control.width - (control.glyph !== "" ? 42 : 16))
                text: control.text
                color: control.primary ? Theme.ink : Theme.text
                font.pixelSize: control.textSize
                font.weight: control.primary ? Font.DemiBold : Font.Medium
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
            }
        }
    }

    scale: down ? 0.97 : 1
    Behavior on scale { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }

    background: Rectangle {
        radius: height / 2
        color: control.primary
               ? (control.down ? Qt.darker(control.tone, 1.15) : control.hovered ? Qt.lighter(control.tone, 1.06) : control.tone)
               : (control.down ? Theme.line : control.hovered ? Theme.raised : Theme.glass)
        border.width: control.primary ? 0 : 1
        border.color: Theme.line

        Behavior on color { ColorAnimation { duration: 140 } }

        // The main button glows, more when pointed at
        Repeater {
            model: control.primary ? 5 : 0
            Rectangle {
                required property int index
                z: -1
                anchors.fill: parent
                anchors.margins: -3 * (index + 1)
                radius: height / 2
                color: control.tone
                opacity: control.enabled ? (control.hovered ? 0.075 : 0.04) : 0
                Behavior on opacity { NumberAnimation { duration: 220 } }
            }
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: -4
            radius: height / 2
            color: "transparent"
            border.width: 2
            border.color: Theme.lit
            visible: control.visualFocus
        }
    }
}
