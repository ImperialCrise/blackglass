pragma Singleton
import QtQuick
QtObject {
    property bool linked: false
    property bool linking: false
    signal failed(string message)
    function link() { linking = true }
    function unlink() { linked = false }
    function wake(mac) {}
}
