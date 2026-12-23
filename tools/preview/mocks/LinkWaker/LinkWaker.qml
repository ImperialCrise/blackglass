pragma Singleton
import QtQuick
QtObject {
    signal failed(string message)
    function wake(link, mac) {}
}
