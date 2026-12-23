import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Updater 1.0

// What the new version brings, then its arrival. Nothing starts without a click.
Popup {
    id: card

    readonly property bool working: Updater.state === Updater.Downloading || Updater.state === Updater.Unpacking || Updater.state === Updater.Restarting
    // Never in the middle of a session, even one opened from the menu bar while this was open
    property bool streaming: false
    onStreamingChanged: if (streaming) close()

    readonly property bool locked: Updater.problem === Updater.NotAllowed
    readonly property bool stuck: Updater.problem === Updater.BadPlace || Updater.problem === Updater.Refused

    anchors.centerIn: Overlay.overlay
    width: 460
    padding: 32
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    // Someone is looking: no second click to restart
    onOpened: {
        action.forceActiveFocus()
        finish()
    }
    Connections {
        target: Updater
        function onChanged() { card.finish() }
    }
    function finish() {
        if (opened && !streaming && Updater.state === Updater.Ready && Updater.problem === Updater.None) {
            Updater.install()
        }
    }

    Overlay.modal: Rectangle { color: Qt.alpha(Theme.deep, 0.72) }
    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 180 }
        NumberAnimation { property: "scale"; from: 0.95; to: 1; duration: 320; easing.type: Easing.OutCubic }
    }
    exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: 120 } }

    background: Rectangle {
        radius: 26
        color: Theme.glass
        border.color: Theme.line
        // A light on the upper edge of the glass
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width * 0.7
            height: 1.5
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 0.5; color: Theme.lit }
                GradientStop { position: 1; color: "transparent" }
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: 0

        RowLayout {
            spacing: 16
            Rectangle {
                implicitWidth: 52
                implicitHeight: 52
                radius: 26
                color: Theme.litDeep
                Glyph { anchors.centerIn: parent; name: "update"; size: 26; color: Theme.lit; thickness: 2 }
            }
            Column {
                spacing: 2
                Text {
                    textFormat: Text.PlainText
                    text: "Blackglass " + Updater.version
                    color: Theme.text
                    font.pixelSize: 24
                    font.weight: Font.DemiBold
                    font.letterSpacing: -0.4
                }
                Text {
                    textFormat: Text.PlainText
                    text: qsTr("A new version is ready for you")
                    color: Theme.muted
                    font.pixelSize: 14
                }
            }
        }

        Column {
            Layout.fillWidth: true
            Layout.topMargin: 24
            spacing: 12
            Repeater {
                model: Updater.notes
                Row {
                    id: line
                    required property string modelData
                    width: parent.width
                    spacing: 12
                    Rectangle { y: 7; width: 6; height: 6; radius: 3; color: Theme.lit }
                    Text {
                        textFormat: Text.PlainText
                        width: line.width - 18
                        text: line.modelData
                        color: Theme.text
                        font.pixelSize: 15
                        lineHeight: 1.15
                        wrapMode: Text.Wrap
                    }
                }
            }
        }

        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.topMargin: 22
            wrapMode: Text.Wrap
            font.pixelSize: 13
            lineHeight: 1.15
            color: Updater.problem === Updater.None ? Theme.muted : Theme.standby
            text: Updater.problem === Updater.Offline ? qsTr("The download stopped. Check your connection, then try again.")
                : Updater.problem === Updater.Forged ? qsTr("The download could not be verified, so it was thrown away. Nothing has changed.")
                : Updater.problem === Updater.BadPlace ? qsTr("Drag Blackglass into the Applications folder and open it from there: it can then update itself.")
                : Updater.problem === Updater.Refused ? qsTr("macOS does not let Blackglass replace itself. Download it by hand this time.")
                : card.locked ? qsTr("macOS wants your permission first. Allow Blackglass in Privacy & Security, App Management, then try again.")
                : qsTr("Your PC stays paired. macOS may ask for some permissions again, such as the mic.")
        }

        // The buttons, or what is going on
        Item {
            Layout.fillWidth: true
            Layout.topMargin: 26
            implicitHeight: 52

            RowLayout {
                anchors.fill: parent
                spacing: 12
                visible: !card.working
                PillButton {
                    id: action
                    Layout.fillWidth: true
                    primary: true
                    text: card.locked ? qsTr("Open System Settings") : card.stuck ? qsTr("Open the download page") : Updater.problem === Updater.None ? qsTr("Update") : qsTr("Try again")
                    onClicked: {
                        if (card.locked) {
                            Updater.openPermission()
                        }
                        else if (card.stuck) {
                            Updater.openDownloadPage()
                            card.close()
                        }
                        else {
                            Updater.download()
                        }
                    }
                }
                PillButton {
                    implicitHeight: 52
                    text: card.locked ? qsTr("Try again") : qsTr("Later")
                    onClicked: card.locked ? Updater.install() : card.close()
                }
            }

            Column {
                width: parent.width
                anchors.verticalCenter: parent.verticalCenter
                spacing: 12
                visible: card.working
                Item {
                    width: parent.width
                    height: 18
                    Text {
                        textFormat: Text.PlainText
                        text: Updater.state === Updater.Downloading ? qsTr("Downloading…") : Updater.state === Updater.Unpacking ? qsTr("Verifying…") : qsTr("Restarting…")
                        color: Theme.text
                        font.pixelSize: 14
                    }
                    Text {
                        textFormat: Text.PlainText
                        anchors.right: parent.right
                        visible: Updater.state === Updater.Downloading
                        text: Math.floor(Updater.progress * 100) + " %"
                        color: Theme.muted
                        font.pixelSize: 14
                        font.features: { "tnum": 1 }
                    }
                }
                Rectangle {
                    id: track
                    width: parent.width
                    height: 6
                    radius: 3
                    color: Theme.line
                    Rectangle {
                        id: fill
                        width: Math.max(6, track.width * (Updater.state === Updater.Downloading ? Updater.progress : 1))
                        height: 6
                        radius: 3
                        color: Theme.lit
                        clip: true
                        Behavior on width { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
                        // It still runs when the bar no longer moves
                        Rectangle {
                            width: 70
                            height: 6
                            gradient: Gradient {
                                orientation: Gradient.Horizontal
                                GradientStop { position: 0; color: "transparent" }
                                GradientStop { position: 0.5; color: "white" }
                                GradientStop { position: 1; color: "transparent" }
                            }
                            NumberAnimation on x {
                                running: card.visible && card.working
                                loops: Animation.Infinite
                                from: -70
                                to: track.width
                                duration: 1500
                            }
                        }
                    }
                }
            }
        }
    }
}
