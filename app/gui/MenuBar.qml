import QtQuick
import Qt.labs.platform as Mac

// The PC in the menu bar of the Mac: see whether it is on, wake it or open it without looking for the app.
Mac.SystemTrayIcon {
    id: bar

    // PcView.qml, which knows the PC and what can be done with it
    property var home
    readonly property var pc: home ? home.pc : null
    readonly property bool awake: pc !== null && pc.online

    signal opened()
    signal closed()
    signal showWanted()
    signal homeWanted()

    icon.source: "qrc:/res/menubar.svg"
    icon.mask: true
    tooltip: "Blackglass"

    menu: Mac.Menu {
        onAboutToShow: bar.opened()
        onAboutToHide: bar.closed()

        Mac.MenuItem {
            enabled: false
            text: !bar.pc ? qsTr("No PC yet")
                  : bar.home.waking ? qsTr("%1 is waking up…").arg(bar.pc.name)
                  : bar.pc.unknown ? qsTr("Looking for %1…").arg(bar.pc.name)
                  : bar.awake ? qsTr("%1 is on").arg(bar.pc.name) : qsTr("%1 is asleep or off").arg(bar.pc.name)
        }
        Mac.MenuSeparator {}
        Mac.MenuItem {
            visible: bar.awake && bar.pc.paired
            text: qsTr("Connect")
            onTriggered: {
                bar.homeWanted()
                bar.home.mainAction()
            }
        }
        Mac.MenuItem {
            visible: bar.pc !== null && !bar.awake && bar.pc.wakeable
            enabled: bar.home !== null && !bar.home.waking
            text: qsTr("Wake and connect")
            onTriggered: {
                bar.homeWanted()
                bar.home.wake()
            }
        }
        Mac.MenuItem {
            text: qsTr("Open Blackglass")
            onTriggered: bar.showWanted()
        }
        Mac.MenuSeparator {}
        Mac.MenuItem {
            text: qsTr("Quit")
            onTriggered: Qt.quit()
        }
    }
}
