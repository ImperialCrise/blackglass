import QtQuick

// What is left to do before the first connection. `current` is the step under way, those before are done.
Row {
    id: steps
    property int current: 0
    property var steps: []
    signal opened(int index)
    spacing: 12

    Repeater {
        model: steps.steps

        Rectangle {
            id: card
            required property var modelData
            required property int index
            readonly property bool done: index < steps.current
            readonly property bool now: index === steps.current

            width: (steps.width - (steps.steps.length - 1) * steps.spacing) / steps.steps.length
            height: steps.height
            radius: 20
            color: now ? Theme.litDeep : Theme.glass
            border.width: 1
            border.color: now ? Qt.alpha(Theme.lit, 0.45) : Theme.line
            Behavior on color { ColorAnimation { duration: 400 } }

            Rectangle {
                id: badge
                x: 16
                y: 16
                width: 28
                height: 28
                radius: 14
                color: card.done ? Theme.lit : "transparent"
                border.width: 1.5
                border.color: card.done || card.now ? Theme.lit : Theme.line
                Text {
                    textFormat: Text.PlainText
                    anchors.centerIn: parent
                    visible: !card.done
                    text: card.index + 1
                    color: card.now ? Theme.lit : Theme.muted
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                }
                Glyph {
                    anchors.centerIn: parent
                    visible: card.done
                    name: "check"
                    size: 18
                    thickness: 2.6
                    color: Theme.ink
                }
            }

            Column {
                anchors.left: badge.right
                anchors.leftMargin: 14
                anchors.right: parent.right
                anchors.rightMargin: 14
                y: 14
                spacing: 4
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    text: card.modelData.text
                    color: card.now || card.done ? Theme.text : Theme.muted
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    text: card.modelData.detail
                    color: Theme.muted
                    font.pixelSize: 13
                    lineHeight: 1.15
                    wrapMode: Text.Wrap
                }
                PillButton {
                    visible: !!card.modelData.link && !card.done
                    height: 30
                    textSize: 13
                    text: card.modelData.link || ""
                    onClicked: steps.opened(card.index)
                }
            }
        }
    }
}
