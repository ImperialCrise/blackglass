import QtQuick
import QtQuick.Templates as T

// Exclusive choice that says what each side does. `options`: [{ glyph, text, detail, value }].
// Emits picked(value) when the user chooses.
Rectangle {
    id: root

    property var options: []
    property var value
    readonly property int current: {
        for (var i = 0; i < options.length; i++) {
            if (options[i].value === value) return i
        }
        return -1
    }
    signal picked(var value)

    implicitWidth: 330
    implicitHeight: 58
    radius: 20
    color: Theme.glass
    border.width: 1
    border.color: Theme.line

    readonly property real segmentWidth: (width - 8) / Math.max(1, options.length)

    Rectangle {
        x: 4 + Math.max(0, root.current) * root.segmentWidth
        y: 4
        width: root.segmentWidth
        height: root.height - 8
        radius: 16
        visible: root.current >= 0
        color: Theme.litDeep
        border.width: 1
        border.color: Qt.alpha(Theme.lit, 0.45)
        Behavior on x { NumberAnimation { duration: 320; easing.type: Easing.OutBack; easing.overshoot: 0.9 } }
    }

    Repeater {
        model: root.options

        T.AbstractButton {
            id: segment
            required property var modelData
            required property int index
            readonly property bool current: root.current === index

            x: 4 + index * root.segmentWidth
            y: 4
            width: root.segmentWidth
            height: root.height - 8
            hoverEnabled: true
            activeFocusOnTab: true
            Accessible.role: Accessible.RadioButton
            Accessible.name: modelData.text
            Accessible.description: modelData.detail
            Accessible.checked: current
            onClicked: root.picked(modelData.value)
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()

            contentItem: Item {
                Glyph {
                    id: icon
                    x: 14
                    anchors.verticalCenter: parent.verticalCenter
                    name: segment.modelData.glyph
                    size: 22
                    color: segment.current ? Theme.lit : segment.hovered ? Theme.text : Theme.muted
                }
                Column {
                    anchors.left: icon.right
                    anchors.leftMargin: 11
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 1
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        text: segment.modelData.text
                        color: segment.current || segment.hovered ? Theme.text : Theme.muted
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        text: segment.modelData.detail
                        color: Theme.muted
                        font.pixelSize: 12
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: 9
                        elide: Text.ElideRight
                    }
                }
            }

            background: Rectangle {
                radius: 16
                color: segment.hovered && !segment.current ? "#0affffff" : "transparent"
                border.width: segment.visualFocus ? 2 : 0
                border.color: Theme.lit
                Behavior on color { ColorAnimation { duration: 140 } }
            }
        }
    }
}
