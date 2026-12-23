pragma Singleton
import QtQuick
QtObject {
    signal computerAddCompleted(var success, var detectedPortBlocking)
    signal quitAppCompleted(var error)
    function startPolling() {}
    function stopPollingAsync() {}
    function addNewHostManually(address) {
        console.log("add requested: [" + address + "]")
        if (Qt.application.arguments[Qt.application.arguments.length - 2] === "addko") computerAddCompleted(false, false)
    }
}
