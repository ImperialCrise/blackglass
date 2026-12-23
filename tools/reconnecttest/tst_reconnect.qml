import QtQuick
import QtQuick.Controls
import QtTest
import Session 1.0

// Plays a network outage in front of the real StreamSegue.qml, with fake sessions.
// Usage: qmltestrunner -platform offscreen -import tools/reconnecttest/imports -input tools/reconnecttest/tst_reconnect.qml
Item {
    width: 900
    height: 600

    // What main.qml usually provides
    QtObject {
        id: window
        property bool visible: true
        // macOS handles what was waiting while the window opens: the session that just ended is deleted there
        property var ending: null
        onVisibleChanged: if (visible && ending) {
            ending.destroy()
            ending = null
            test.wait(20)
        }
    }
    QtObject { id: toolBar; property bool visible: true }
    QtObject {
        id: streamSegueErrorDialog
        property string text: ""
        property bool quitAfter: false
        property int opened: 0
        function open() { opened++ }
    }
    StackView { id: stackView; anchors.fill: parent; initialItem: Item {} }

    Component { id: sessions; Session {} }

    TestCase {
        id: test
        name: "Reconnection"
        when: windowShown

        property var segue: null
        property var reconnector: null

        function init() {
            streamSegueErrorDialog.text = ""
            streamSegueErrorDialog.opened = 0
            window.visible = true
            var component = Qt.createComponent("../../app/gui/StreamSegue.qml")
            compare(component.status, Component.Ready, component.errorString())
            segue = stackView.push(component, {"appName": "Desktop", "session": sessions.createObject(stackView)}, StackView.Immediate)
            tryCompare(segue.session, "starts", 1)
            reconnector = null
            for (var i = 0; i < segue.resources.length; i++) {
                if (segue.resources[i].gaveUp !== undefined) reconnector = segue.resources[i]
            }
            verify(reconnector)
        }

        function cleanup() {
            tryCompare(stackView, "busy", false)
            if (stackView.depth > 1) stackView.pop(StackView.Immediate)
        }

        function stream() {
            segue.session.connectionStarted()
            verify(!window.visible)
        }

        function answer() {
            var next = sessions.createObject(stackView)
            reconnector.ready(next)
            compare(segue.session, next)
            tryCompare(next, "starts", 1)
            return next
        }

        function test_reseauPerduPuisRevenu() {
            stream()
            segue.session.lose()
            verify(segue.reconnecting)
            verify(window.visible)
            compare(stackView.depth, 2)
            compare(reconnector.starts, 1)

            // A first attempt fails, the next one goes through
            answer().lose()
            compare(reconnector.starts, 2)
            answer().connectionStarted()
            verify(!segue.reconnecting)
            verify(!window.visible)
            compare(streamSegueErrorDialog.text, "")

            // Then quit normally
            segue.session.sessionFinished(0)
            tryCompare(stackView, "depth", 1)
            compare(streamSegueErrorDialog.opened, 0)
        }

        function test_sessionSupprimeeQuandLaFenetreRevient() {
            stream()
            window.ending = segue.session
            segue.session.lose()
            verify(segue.reconnecting)
            compare(reconnector.starts, 1)
            compare(reconnector.missing, 0)
            answer().connectionStarted()
            verify(!segue.reconnecting)
        }

        function test_reglagesChangesDepuisLEncoche() {
            stream()
            segue.session.settingsChanged = true
            segue.session.connectionLost = true
            segue.session.sessionFinished(0)
            verify(segue.reconnecting)
            compare(segue.stageText, "Applying your settings…")
            compare(reconnector.starts, 1)

            // If the PC does not follow, it becomes an ordinary outage
            answer().lose()
            compare(segue.stageText, "Connection lost, bringing it back…")
            answer().connectionStarted()
            verify(!segue.reconnecting)
            compare(streamSegueErrorDialog.text, "")
        }

        function test_deconnexionVoulue() {
            stream()
            segue.session.sessionFinished(0)
            compare(reconnector.starts, 0)
            tryCompare(stackView, "depth", 1)
        }

        function test_annulerPendantLAttente() {
            stream()
            segue.session.lose()
            segue.cancelReconnection()
            compare(reconnector.cancels, 1)
            tryCompare(stackView, "depth", 1)
            compare(streamSegueErrorDialog.opened, 0)
        }

        function test_annulerPendantUnEssai() {
            stream()
            segue.session.lose()
            var next = answer()
            segue.cancelReconnection()
            compare(next.interrupts, 1)
            compare(stackView.depth, 2)
            next.lose()
            compare(reconnector.starts, 1)
            tryCompare(stackView, "depth", 1)
            compare(streamSegueErrorDialog.opened, 0)
        }

        function test_abandon() {
            stream()
            segue.session.lose()
            reconnector.gaveUp()
            tryCompare(stackView, "depth", 1)
            compare(streamSegueErrorDialog.opened, 1)
        }

        function test_vraieErreurDuPc() {
            stream()
            segue.session.displayLaunchError("PC error")
            segue.session.sessionFinished(0)
            compare(reconnector.starts, 0)
            tryCompare(stackView, "depth", 1)
            compare(streamSegueErrorDialog.opened, 1)
        }
    }
}
