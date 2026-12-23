pragma Singleton
import QtQuick
QtObject {
    enum State { Idle, Checking, UpToDate, Available, Downloading, Unpacking, Ready, Restarting }
    enum Problem { None, Offline, Forged, BadPlace, Refused, NotAllowed }
    property int state: Updater.Idle
    property int problem: Updater.None
    readonly property bool available: state >= Updater.Available
    property string version: "1.2.0"
    property var notes: ["Choose your mic and your speakers from the notch", "The picture fits external monitors", "Update Blackglass from Blackglass, as you just did"]
    property real progress: 0.42
    property var calls: []
    signal changed()
    signal progressed()
    signal installed()
    function check(byHand) { calls.push("check " + byHand) }
    function download() { calls.push("download"); state = Updater.Downloading; changed() }
    function install() { calls.push("install"); state = Updater.Restarting; changed(); return true }
    function openPermission() { calls.push("permission") }
    function openDownloadPage() { calls.push("page") }
}
