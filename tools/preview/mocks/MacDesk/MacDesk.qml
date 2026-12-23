pragma Singleton
import QtQuick
QtObject {
    property bool canAuthenticate: true
    property bool openAtLogin: false
    property bool openedByLogin: false
    property bool quitting: false
    signal authenticated(bool allowed)
    function authenticate(reason) { authenticated(true) }
    function threeFingersTaken() { return true }
    function openTrackpadSettings() {}
}
