import QtQuick
import QtQuick.Templates as T

// Exclusive choice. `options`: [{ text, value }]. Emits picked(value) when the user chooses.
Rectangle {
    id: root

    property var options: []
    property var value
    property int padding: 30
    signal picked(var value)

    implicitWidth: row.implicitWidth + 6
    implicitHeight: 38
    radius: height / 2
    color: Theme.panel
    border.width: 1
    border.color: Theme.line

    Row {
        id: row
        x: 3
        y: 3

        Repeater {
            model: root.options

            T.AbstractButton {
                id: segment
                required property var modelData
                readonly property bool current: root.value === modelData.value

                implicitWidth: segmentLabel.implicitWidth + root.padding
                implicitHeight: root.height - 6
                hoverEnabled: true
                activeFocusOnTab: true
                onClicked: root.picked(modelData.value)
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()

                contentItem: Text {
                    textFormat: Text.PlainText
                    id: segmentLabel
                    text: segment.modelData.text
                    color: segment.current ? Theme.text : (segment.hovered ? Theme.text : Theme.muted)
                    font.pixelSize: 13
                    font.weight: Font.Medium
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }

                background: Rectangle {
                    radius: height / 2
                    color: segment.current ? Theme.line : "transparent"
                    border.width: segment.visualFocus ? 2 : 0
                    border.color: Theme.lit
                    Behavior on color { ColorAnimation { duration: 140 } }
                }
            }
        }
    }
}
