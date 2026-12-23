pragma Singleton
import QtQuick
QtObject {
    function enable() {}
    function disable() {}
    function notifyWindowFocus(focused) {}
    function getConnectedGamepads() { return 0 }
}
