import QtQml

QtObject {
    property bool connectionLost: false
    property bool settingsChanged: false
    property var launchWarnings: []
    property int starts: 0
    property int interrupts: 0

    signal stageStarting(string stage)
    signal stageFailed(string stage, int errorCode, string failingPorts)
    signal connectionStarted()
    signal displayLaunchError(string text)
    signal quitStarting()
    signal sessionFinished(int portTestResult)

    function initialize(window) { return true }
    function start() { starts++ }
    function interrupt() { interrupts++ }

    function lose() {
        connectionLost = true
        displayLaunchError("Connection terminated")
        sessionFinished(0)
    }
}
