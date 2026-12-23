import QtQuick
import QtQuick.Controls
import Updater 1.0

// Usage: qml -I tools/preview/mocks tools/preview/Preview.qml -- <state> <image.png>
// States: on, several, busy, off, waking, unpaired, pairing, empty, settings0 to settings6, add, adding, addko,
// update, updating (closed card), update1 (progress), update2 to update4 (problems)
QtObject {
    id: preview
    property string initialView: Qt.resolvedUrl("../../app/gui/PcView.qml")
    property bool isGuiLaunch: true
    readonly property string scenario: Qt.application.arguments[Qt.application.arguments.length - 2]
    readonly property string output: Qt.application.arguments[Qt.application.arguments.length - 1]
    property var win
    property Component probe: Qt.createComponent(Qt.resolvedUrl("../../app/gui/main.qml"))

    function find(item, test) {
        if (test(item)) return item
        for (var i = 0; i < item.children.length; i++) {
            var hit = find(item.children[i], test)
            if (hit) return hit
        }
        return null
    }

    Component.onCompleted: {
        if (probe.status !== Component.Ready) {
            console.error(probe.errorString())
            Qt.exit(1)
            return
        }
        win = probe.createObject(null)
        setup.start()
    }

    property Timer setup: Timer {
        interval: 700
        onTriggered: {
            var stack = find(win.contentItem, function(i) { return typeof i.push === "function" && i.depth !== undefined })
            if (!stack) { console.error("no StackView"); Qt.exit(1); return }
            if (scenario === "waking") stack.currentItem.mainAction()
            if (scenario === "several") stack.currentItem.select(1)
            if (scenario.indexOf("add") === 0) {
                // adding: address in progress; addko: PC unreachable
                stack.currentItem.mainAction()
                if (scenario !== "add") {
                    var field = find(win.contentItem.parent, function(i) { return i.placeholderText !== undefined })
                        || find(win.Overlay.overlay || win.contentItem, function(i) { return i.placeholderText !== undefined })
                    if (!field) { console.error("field not found"); Qt.exit(1); return }
                    field.text = " 192.168.1.20 "
                    field.Keys.returnPressed(null)
                }
            }
            if (scenario.indexOf("updat") === 0) {
                Updater.state = scenario === "updating" || scenario === "update1" ? Updater.Downloading : Updater.Available
                Updater.problem = { "update2": Updater.Offline, "update3": Updater.Forged, "update4": Updater.NotAllowed }[scenario] || Updater.None
                if (scenario !== "updating" && scenario !== "updated") win.showUpdate()
            }
            if (scenario === "pairing") stack.currentItem.pair()
            if (scenario.indexOf("settings") === 0) {
                stack.push(Qt.resolvedUrl("../../app/gui/SettingsView.qml"), { "section": Number(scenario.slice(8)) }, StackView.Immediate)
            }
            shoot.start()
        }
    }

    property Timer shoot: Timer {
        interval: 1500
        onTriggered: {
            // The window root is not a QML object: everything is moved into a frame that can be captured.
            var root = win.header.parent
            while (root.parent) root = root.parent
            var shot = frame.createObject(root, { "width": win.width, "height": win.height })
            var parts = []
            for (var i = 0; i < root.children.length; i++) {
                if (root.children[i] !== shot) parts.push(root.children[i])
            }
            parts.forEach(function(part) { part.parent = shot })
            shot.grabToImage(function(result) {
                console.log(result.saveToFile(output) ? "image ok" : "image KO")
                Qt.exit(0)
            })
        }
    }

    property Component frame: Rectangle { color: win.color }
}
