import QtQuick
import QtQuick.Shapes

// Small line icons, drawn on a 24 x 24 grid.
Shape {
    id: glyph

    property string name
    property color color: Theme.text
    property real size: 20
    property real thickness: name === "more" ? 2.8 : 1.8

    readonly property var paths: ({
        "plus": "M12 5V19M5 12H19",
        "settings": "M4 8H13M17 8H20M4 16H7M11 16H20M13 8a2 2 0 1 0 4 0a2 2 0 1 0 -4 0M7 16a2 2 0 1 0 4 0a2 2 0 1 0 -4 0",
        "screen": "M5 4H19a2 2 0 0 1 2 2V14a2 2 0 0 1 -2 2H5a2 2 0 0 1 -2 -2V6a2 2 0 0 1 2 -2ZM12 16V20M8 20H16",
        "gamepad": "M8 7H16C20 7 21.5 12 21.3 16C21.2 18.6 18.6 18.6 17 16.5L15.6 14.6H8.4L7 16.5C5.4 18.6 2.8 18.6 2.7 16C2.5 12 4 7 8 7ZM8.5 9.4V12.4M7 10.9H10M15.4 10.4H15.5M17.2 12H17.3",
        "home": "M4 11L12 4.5L20 11M6 9.5V19H18V9.5M10 19V14H14V19",
        "away": "M12 3.5a8.5 8.5 0 1 0 0 17a8.5 8.5 0 1 0 0 -17ZM3.5 12H20.5M12 3.5C15 6 15.5 9 15.5 12C15.5 15 15 18 12 20.5M12 3.5C9 6 8.5 9 8.5 12C8.5 15 9 18 12 20.5",
        "more": "M6 12H6.01M12 12H12.01M18 12H18.01",
        "back": "M14.5 6L8.5 12L14.5 18",
        "next": "M9.5 6L15.5 12L9.5 18",
        "check": "M5.5 12.5L10 17L18.5 7.5",
        "update": "M12 4V14.5M7.5 10.5L12 15L16.5 10.5M5 19H19",
        "power": "M12 4V11.5M7.4 7A7 7 0 1 0 16.6 7"
    })

    width: size
    height: size
    preferredRendererType: Shape.CurveRenderer

    ShapePath {
        strokeColor: glyph.color
        strokeWidth: glyph.thickness * glyph.size / 24
        fillColor: "transparent"
        capStyle: ShapePath.RoundCap
        joinStyle: ShapePath.RoundJoin
        scale: Qt.size(glyph.size / 24, glyph.size / 24)
        PathSvg { path: glyph.paths[glyph.name] || "" }
    }
}
