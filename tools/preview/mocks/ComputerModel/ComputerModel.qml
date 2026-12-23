import QtQuick
ListModel {
    signal pairingCompleted(var error)
    signal connectionTestCompleted(int result, string blockedPorts)
    function initialize(manager) {
        var s = Qt.application.arguments[Qt.application.arguments.length - 2]
        if (s === "empty" || s === "story" || s.indexOf("add") === 0) return
        append({ "uuid": "1", "name": "Gaming PC", "mac": "", "online": s !== "off" && s !== "waking", "paired": s !== "unpaired" && s !== "pairing",
                 "busy": s === "busy", "wakeable": true, "statusUnknown": false, "serverSupported": true, "details": "" })
        if (s === "several") {
            append({ "uuid": "2", "name": "Studio", "mac": "", "online": false, "paired": true, "busy": false, "wakeable": true, "statusUnknown": false, "serverSupported": true, "details": "" })
            append({ "uuid": "3", "name": "Living room", "mac": "", "online": true, "paired": true, "busy": false, "wakeable": true, "statusUnknown": false, "serverSupported": true, "details": "" })
        }
    }
    // For the film: a new PC shows up, then gets allowed
    function appear() {
        append({ "uuid": "1", "name": "Gaming PC", "mac": "", "online": true, "paired": false, "busy": false, "wakeable": true, "statusUnknown": false, "serverSupported": true, "details": "" })
    }
    function allow() {
        setProperty(0, "paired", true)
        pairingCompleted(undefined)
    }
    function generatePinString() { return "4071" }
    function pairComputer(index, pin) {}
    function wakeComputer(index) {}
}
