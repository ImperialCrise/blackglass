import QtQuick

// A slab of black glass with a notch that pours light on it: mint when the PC is on, amber when it sleeps.
// Each light is painted once and only faded afterwards, so that nothing is redrawn while it moves.
Item {
    id: glass

    property bool lit: false
    property bool waking: false
    property bool searching: false
    // Lively only when it is the one in front, in a window being used
    property bool lively: true
    default property alias content: inside.data

    readonly property real notchWidth: Math.max(110, width * 0.19)
    readonly property real notchHeight: 24
    readonly property real corner: 24

    // Light of the slab on what is around it
    component Halo: Canvas {
        property color tone
        x: -glass.width * 0.25
        y: -glass.height * 0.3
        width: glass.width * 1.5
        height: glass.height * 1.7
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            var pool = function(cx, cy, rx, ry, strength) {
                ctx.save()
                ctx.translate(cx, cy)
                ctx.scale(rx, ry)
                var g = ctx.createRadialGradient(0, 0, 0, 0, 0, 1)
                for (var i = 0; i <= 8; i++) {
                    var t = i / 8
                    g.addColorStop(t, Qt.alpha(tone, strength * Math.pow(1 - t, 2.2)))
                }
                ctx.fillStyle = g
                ctx.fillRect(-1, -1, 2, 2)
                ctx.restore()
            }
            pool(width / 2, height * 0.36, width * 0.5, height * 0.42, 0.2)
            // As on a table, under the slab
            pool(width / 2, glass.height * 1.325, glass.width * 0.46, 30, 0.42)
        }
    }

    // Light inside the glass
    component Beam: Canvas {
        property color tone
        property real strength: 1
        anchors.fill: parent
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            glass.outline(ctx, 0.75)
            ctx.clip()
            var cx = width / 2
            var fall = function(rx, ry, amount, power) {
                ctx.save()
                ctx.translate(cx, glass.notchHeight - 6)
                ctx.scale(rx, ry)
                var g = ctx.createRadialGradient(0, 0, 0, 0, 0, 1)
                for (var i = 0; i <= 10; i++) {
                    var t = i / 10
                    g.addColorStop(t, Qt.alpha(tone, amount * strength * Math.pow(1 - t, power)))
                }
                ctx.fillStyle = g
                ctx.fillRect(-1, -1, 2, 2)
                ctx.restore()
            }
            fall(width * 0.62, height * 0.98, 0.3, 1.7)
            fall(glass.notchWidth * 1.15, height * 0.42, 0.42, 2)

            // Pixels waking up in the light
            ctx.fillStyle = tone
            var step = 14
            for (var y = glass.notchHeight + 16; y < height - 10; y += step) {
                for (var x = (width % step) / 2; x < width; x += step) {
                    var dx = (x - cx) / (width * 0.56)
                    var dy = y / (height * 0.86)
                    var light = 1 - Math.sqrt(dx * dx + dy * dy)
                    if (light > 0) {
                        ctx.globalAlpha = light * light * 0.4 * strength
                        ctx.fillRect(Math.round(x), Math.round(y), 1.5, 1.5)
                    }
                }
            }
            ctx.globalAlpha = 1

            // The edge catches the light, more at the top
            var edge = ctx.createRadialGradient(cx, 0, 0, cx, 0, width * 0.66)
            edge.addColorStop(0, Qt.alpha(tone, 0.95 * strength))
            edge.addColorStop(0.45, Qt.alpha(tone, 0.4 * strength))
            edge.addColorStop(1, Qt.alpha(tone, 0.07 * strength))
            glass.outline(ctx, 0.75)
            ctx.strokeStyle = edge
            ctx.lineWidth = 1.5
            ctx.stroke()
        }
    }

    function outline(ctx, inset) {
        var w = width - 2 * inset, h = height - 2 * inset
        ctx.beginPath()
        ctx.roundedRect(inset, inset, w, h, corner, corner)
    }

    Halo {
        tone: Theme.lit
        opacity: glass.lit ? 0.85 + 0.15 * breath.level : 0
        Behavior on opacity { enabled: !glass.lit || breath.level === 0; NumberAnimation { duration: 700 } }
    }
    Halo {
        tone: Theme.standby
        opacity: glass.lit ? 0 : glass.waking ? 0.45 + 0.4 * breath.level : glass.searching ? 0 : 0.28
        Behavior on opacity { enabled: !glass.waking; NumberAnimation { duration: 700 } }
    }

    // The glass itself
    Canvas {
        anchors.fill: parent
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            glass.outline(ctx, 0.75)
            var body = ctx.createLinearGradient(0, 0, 0, height)
            body.addColorStop(0, "#0f1619")
            body.addColorStop(0.5, "#080c0e")
            body.addColorStop(1, "#05080a")
            ctx.fillStyle = body
            ctx.fill()
            ctx.strokeStyle = "#263138"
            ctx.lineWidth = 1.5
            ctx.stroke()
        }
    }

    Beam {
        tone: Theme.lit
        opacity: glass.lit ? 0.9 + 0.1 * breath.level : glass.searching ? 0.4 : 0
        Behavior on opacity { enabled: !glass.lit || breath.level === 0; NumberAnimation { duration: 700 } }
    }
    Beam {
        tone: Theme.standby
        strength: 0.62
        opacity: glass.lit || glass.searching ? 0 : glass.waking ? 0.55 + 0.45 * breath.level : 0.42
        Behavior on opacity { enabled: !glass.waking; NumberAnimation { duration: 700 } }
    }

    // Reflections: one that stays, one that follows the pointer
    Canvas {
        id: sheen
        anchors.fill: parent
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            glass.outline(ctx, 1.5)
            ctx.clip()
            // Only in the corner: nothing must cross the name
            var g = ctx.createLinearGradient(width, 0, width * 0.8, height * 0.62)
            g.addColorStop(0, "#14ffffff")
            g.addColorStop(0.6, "#07ffffff")
            g.addColorStop(1, "#00ffffff")
            ctx.fillStyle = g
            ctx.beginPath()
            ctx.moveTo(width * 0.74, 0)
            ctx.lineTo(width, 0)
            ctx.lineTo(width, height * 0.72)
            ctx.closePath()
            ctx.fill()
        }
    }

    Item {
        anchors.fill: parent
        anchors.margins: 1.5
        clip: true
        Canvas {
            id: gleam
            width: 460
            height: 460
            x: hover.point.position.x - width / 2
            y: hover.point.position.y - height / 2
            opacity: hover.hovered && glass.lively ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 350 } }
            onPaint: {
                var ctx = getContext("2d")
                ctx.reset()
                var g = ctx.createRadialGradient(width / 2, height / 2, 0, width / 2, height / 2, width / 2)
                g.addColorStop(0, "#12ffffff")
                g.addColorStop(0.5, "#06ffffff")
                g.addColorStop(1, "#00ffffff")
                ctx.fillStyle = g
                ctx.fillRect(0, 0, width, height)
            }
        }
    }
    HoverHandler { id: hover }

    // Looking for a PC: waves leave the notch
    Item {
        anchors.fill: parent
        anchors.margins: 1.5
        clip: true
        visible: glass.searching
        Repeater {
            model: 3
            Rectangle {
                id: wave
                required property int index
                property real progress: 0
                width: glass.notchWidth + progress * glass.width * 1.05
                height: width
                radius: width / 2
                x: (parent.width - width) / 2
                y: glass.notchHeight - 6 - height / 2
                color: "transparent"
                border.width: 1.5
                border.color: Theme.lit
                opacity: 0.5 * (1 - progress) * Math.min(1, progress * 8)
                SequentialAnimation on progress {
                    running: glass.searching && glass.lively
                    PauseAnimation { duration: wave.index * 1100 }
                    NumberAnimation { from: 0; to: 1; duration: 3300; loops: Animation.Infinite; easing.type: Easing.OutSine }
                }
            }
        }
    }

    // The notch, and the light under it
    Canvas {
        id: notch
        readonly property real ear: 8
        anchors.horizontalCenter: parent.horizontalCenter
        width: glass.notchWidth + 2 * ear
        height: glass.notchHeight
        onWidthChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            var r = 11, w = width, h = height
            ctx.beginPath()
            ctx.moveTo(0, 0)
            ctx.quadraticCurveTo(ear, 0, ear, ear)
            ctx.lineTo(ear, h - r)
            ctx.quadraticCurveTo(ear, h, ear + r, h)
            ctx.lineTo(w - ear - r, h)
            ctx.quadraticCurveTo(w - ear, h, w - ear, h - r)
            ctx.lineTo(w - ear, ear)
            ctx.quadraticCurveTo(w - ear, 0, w, 0)
            ctx.closePath()
            ctx.fillStyle = "#000000"
            ctx.fill()
        }

        Rectangle {
            id: lamp
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 6
            width: glass.lit ? 34 : 22
            height: 3
            radius: 1.5
            color: glass.lit || glass.searching ? Theme.lit : Theme.standby
            opacity: glass.waking ? 0.35 + 0.65 * breath.level : 1
            Behavior on width { NumberAnimation { duration: 500; easing.type: Easing.OutBack } }
            Behavior on color { ColorAnimation { duration: 500 } }
        }
    }

    QtObject {
        id: breath
        property real level: 0
    }
    SequentialAnimation {
        running: glass.lively && (glass.lit || glass.waking)
        loops: Animation.Infinite
        onRunningChanged: if (!running) breath.level = 0
        NumberAnimation { target: breath; property: "level"; to: 1; duration: glass.waking ? 750 : 2600; easing.type: Easing.InOutSine }
        NumberAnimation { target: breath; property: "level"; to: 0; duration: glass.waking ? 750 : 2600; easing.type: Easing.InOutSine }
    }

    Item {
        id: inside
        anchors.fill: parent
        anchors.topMargin: glass.notchHeight
    }
}
