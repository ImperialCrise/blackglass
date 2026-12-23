pragma Singleton
import QtQuick
QtObject {
    property bool isDarwin: Qt.platform.os === "osx"
    property bool isWow64: false
    property bool hasDesktopEnvironment: true
    property bool hasBrowser: true
    property bool usesMaterial3Theme: true
    property bool hasHardwareAcceleration: true
    property bool supportsHdr: true
    property string friendlyNativeArchName: "arm64"
    property string versionString: "1.0"
    property string unmappedGamepads: ""
    function startAsyncLoad() {}
    function waitForAsyncLoad() {}
    function refreshDisplays() {}
    function screenAt(x, y) { return 0 }
    function getNativeResolution(i) { return i === 0 ? Qt.rect(0, 0, 2560, 1664) : Qt.rect(0, 0, 0, 0) }
    function getSafeAreaResolution(i) { return i === 0 ? Qt.rect(0, 0, 2560, 1600) : Qt.rect(0, 0, 0, 0) }
}
