import QtQuick
import QtQuick.Controls

// Films the first start on the home screen: searching, a PC found, its code, ready.
// Usage: QSG_RENDER_LOOP=basic QSG_FIXED_ANIMATION_STEP=1 qml -I tools/preview/mocks tools/film/Home.qml -- story <folder>
QtObject {
    id: film
    property string initialView: Qt.resolvedUrl("../../app/gui/PcView.qml")
    property bool isGuiLaunch: true
    readonly property string folder: Qt.application.arguments[Qt.application.arguments.length - 1]
    property Component app: Qt.createComponent(Qt.resolvedUrl("../../app/gui/main.qml"))
    property var win
    property var shot
    property var page
    property int swaps: 0
    property int frames: 0
    readonly property int length: 330

    function find(item, test) {
        if (test(item)) return item
        for (var i = 0; i < item.children.length; i++) {
            var hit = find(item.children[i], test)
            if (hit) return hit
        }
        return null
    }

    Component.onCompleted: {
        if (app.status !== Component.Ready) { console.error(app.errorString()); Qt.exit(1); return }
        win = app.createObject(null)
        setup.start()
    }

    property Timer setup: Timer {
        interval: 900
        onTriggered: {
            film.page = film.find(win.contentItem, function(i) { return typeof i.push === "function" && i.depth !== undefined }).currentItem
            var root = win.header.parent
            while (root.parent) root = root.parent
            film.shot = frame.createObject(root, { "width": win.width, "height": win.height })
            var parts = []
            for (var i = 0; i < root.children.length; i++) if (root.children[i] !== film.shot) parts.push(root.children[i])
            parts.forEach(function(part) { part.parent = film.shot })
            film.pointer = arrow.createObject(film.shot, { "x": 720, "y": 520, "z": 99999 })
            film.running = true
        }
    }
    property bool running: false
    property var pointer

    // What happens, in frames of 1/30 s
    function play(at) {
        if (at === 70) page.computerModel.appear()
        if (at === 100) pointer.go(win.width / 2 + 34, button().y, 800)
        if (at === 132) pointer.press()
        if (at === 135) page.pair()
        if (at === 145) pointer.go(win.width * 0.78, win.height * 0.8, 900)
        if (at === 215) page.computerModel.allow()
        if (at === 245) pointer.go(win.width / 2 + 34, button().y, 900)
        if (at === 290) pointer.press()
    }
    function button() {
        var item = find(page, function(i) { return i.primary === true && i.enabled && i.visible && i.text !== "" })
        return item ? item.mapToItem(shot, item.width / 2, item.height / 2 + 6) : Qt.point(win.width / 2, 300)
    }

    property Connections clock: Connections {
        target: film.win
        function onAfterAnimating() {
            if (!film.running || film.swaps++ % 2) return
            var index = film.frames++
            film.play(index)
            film.shot.grabToImage(function(result) {
                result.saveToFile(film.folder + "/" + String(index).padStart(4, "0") + ".png")
                if (index === film.length - 1) Qt.exit(0)
            })
            if (index === film.length - 1) film.running = false
        }
    }
    property Timer awake: Timer { interval: 16; repeat: true; running: true; onTriggered: if (film.win) film.win.update() }

    property Component frame: Rectangle { color: win.color }
    property Component arrow: Item {
        id: pointerItem
        function go(toX, toY, time) { moveX.to = toX; moveY.to = toY; moveX.duration = moveY.duration = time; moveX.restart(); moveY.restart() }
        function press() { ring.restart() }
        NumberAnimation { id: moveX; target: pointerItem; property: "x"; easing.type: Easing.InOutCubic }
        NumberAnimation { id: moveY; target: pointerItem; property: "y"; easing.type: Easing.InOutCubic }
        Rectangle {
            id: halo
            width: 20; height: 20; radius: 10; x: -10; y: -10
            color: "transparent"; border.color: "#a9f2d8"; border.width: 2; opacity: 0
            ParallelAnimation {
                id: ring
                NumberAnimation { target: halo; property: "scale"; from: 0.6; to: 2.6; duration: 420; easing.type: Easing.OutCubic }
                NumberAnimation { target: halo; property: "opacity"; from: 0.9; to: 0; duration: 420 }
            }
        }
        Canvas {
            width: 24; height: 32
            onPaint: {
                var c = getContext("2d")
                c.scale(1.35, 1.35); c.translate(1, 1)
                c.beginPath()
                var p = [[0, 0], [0, 17], [4.2, 13.2], [7, 19.6], [9.9, 18.3], [7.1, 12.1], [12.6, 12.1]]
                for (var i = 0; i < p.length; i++) c.lineTo(p[i][0], p[i][1])
                c.closePath()
                c.fillStyle = "black"; c.fill()
                c.strokeStyle = "white"; c.lineWidth = 1.3; c.lineJoin = "round"; c.stroke()
            }
        }
    }
}
