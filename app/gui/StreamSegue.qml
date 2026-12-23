import QtQuick
import QtQuick.Controls
import QtQuick.Window

import Reconnector 1.0
import SdlGamepadKeyNavigation 1.0
import Session 1.0
import SystemProperties 1.0

Item {
    property Session session
    property string appName
    property string stageText : isResume ? qsTr("Resuming %1").arg(appName) :
                                           qsTr("Opening %1").arg(appName)
    property bool isResume : false
    property bool quitAfter : false

    // The network dropped: wait for the PC, then reopen the same session
    property bool reconnecting : false
    property bool cancelled : false
    property bool connecting : false

    // True while our functions listen to `session`
    property bool attached : false

    function attachSession()
    {
        session.stageStarting.connect(stageStarting)
        session.stageFailed.connect(stageFailed)
        session.connectionStarted.connect(connectionStarted)
        session.displayLaunchError.connect(displayLaunchError)
        session.quitStarting.connect(quitStarting)
        session.sessionFinished.connect(sessionFinished)
        attached = true
    }

    function detachSession()
    {
        session.stageStarting.disconnect(stageStarting)
        session.stageFailed.disconnect(stageFailed)
        session.connectionStarted.disconnect(connectionStarted)
        session.displayLaunchError.disconnect(displayLaunchError)
        session.quitStarting.disconnect(quitStarting)
        session.sessionFinished.disconnect(sessionFinished)
        attached = false
    }

    function stageStarting(stage)
    {
        if (reconnecting) {
            return
        }

        // Update the spinner text
        stageText = qsTr("Starting %1...").arg(stage)
    }

    function stageFailed(stage, errorCode, failingPorts)
    {
        // Display the error dialog after Session::exec() returns
        streamSegueErrorDialog.text = qsTr("Starting %1 failed: Error %2").arg(stage).arg(errorCode)

        if (failingPorts) {
            streamSegueErrorDialog.text += "\n\n" + qsTr("Check your firewall and port forwarding rules for port(s): %1").arg(failingPorts)
        }
    }

    function connectionStarted()
    {
        if (reconnecting) {
            // Errors from failed attempts no longer count
            streamSegueErrorDialog.text = ""
            reconnecting = false
        }

        // Hide the UI contents so the user doesn't
        // see them briefly when we pop off the StackView
        stageSpinner.visible = false
        stageLabel.visible = false
        hintText.visible = false

        // Hide the window now that streaming has begun
        window.visible = false
    }

    function displayLaunchError(text)
    {
        // Display the error dialog after Session::exec() returns
        streamSegueErrorDialog.text = text
        console.error(text)
    }

    function quitStarting()
    {
        // Reuse this segue view so we stay alive until sessionFinished() fires
        stageText = qsTranslate("QuitSegue", "Quitting %1...").arg(appName)
        stageSpinner.visible = true
        stageLabel.visible = true

        // Show the Qt window again to show quit status
        window.visible = true
    }

    function reconnect()
    {
        detachSession()
        reconnecting = true
        const settingsChanged = session.settingsChanged

        // Before anything else: the session may be deleted as soon as the window opens
        reconnector.start(session)
        session = null

        if (settingsChanged) {
            stageText = qsTr("Applying your settings…")
            hintText.text = qsTr("Your apps stay open on the PC.")
        }
        else {
            stageText = qsTr("Connection lost, bringing it back…")
            hintText.text = qsTr("Your screen comes back by itself as soon as the network does.")
        }
        stageSpinner.visible = true
        stageLabel.visible = true
        hintText.visible = true
        window.visible = true
        SdlGamepadKeyNavigation.enable()
    }

    function cancelReconnection()
    {
        if (!reconnecting || cancelled) {
            return
        }
        cancelled = true
        reconnector.cancel()
        if (connecting) {
            // An attempt is in progress: it finishes, then sessionFinished() takes us out
            stageText = qsTr("Going back…")
            session.interrupt()
        }
        else {
            sessionFinished(0)
        }
    }

    function sessionFinished(portTestResult)
    {
        connecting = false

        if (cancelled) {
            streamSegueErrorDialog.text = ""
        }
        else if (session && session.connectionLost) {
            reconnect()
            return
        }

        reconnecting = false

        if (portTestResult !== 0 && portTestResult !== -1 && streamSegueErrorDialog.text) {
            streamSegueErrorDialog.text += "\n\n" + qsTr("This PC's Internet connection is blocking Moonlight. Streaming over the Internet may not work while connected to this network.")
        }

        // Re-enable GUI gamepad usage now
        SdlGamepadKeyNavigation.enable()

        // Pop the StreamSegue off the stack if this is a GUI-based app launch
        if (!quitAfter) {
            stackView.pop()
        }

        if (quitAfter && !streamSegueErrorDialog.text) {
            // If this was a CLI launch without errors, exit now
            Qt.quit()
        }
        else {
            // Show the Qt window again after streaming
            window.visible = true

            // Display any launch errors. We do this after
            // the Qt UI is visible again to prevent losing
            // focus on the dialog which would impact gamepad
            // users.
            if (streamSegueErrorDialog.text) {
                streamSegueErrorDialog.quitAfter = quitAfter
                streamSegueErrorDialog.open()
            }
        }
    }

    StackView.onDeactivating: {
        // Show the toolbar again when popped off the stack
        toolBar.visible = true

        // Re-enable GUI gamepad usage now
        SdlGamepadKeyNavigation.enable()

        if (attached && session) {
            detachSession()
        }
    }

    StackView.onActivated: {
        // Hide the toolbar before we start loading
        toolBar.visible = false

        attachSession()

        // Ensure the SystemProperties async thread is finished,
        // since it may currently be using the SDL video subsystem
        SystemProperties.waitForAsyncLoad()

        // Kick off the stream
        streamLoader.active = true
    }

    Timer {
        id: startSessionTimer
        onTriggered: {
            if (cancelled) {
                return
            }

            // Garbage collect QML stuff before we start streaming,
            // since we'll probably be streaming for a while and we
            // won't be able to GC during the stream.
            gc()

            // Run the streaming session to completion
            connecting = true
            session.start()
        }
    }

    Reconnector {
        id: reconnector
        onReady: function(next) {
            session = next
            attachSession()
            streamLoader.active = false
            streamLoader.active = true
        }
        onGaveUp: {
            streamSegueErrorDialog.text = qsTr("The PC has not answered for 5 minutes. Check your connection, and your VPN if you are away from home.")
            sessionFinished(0)
        }
    }

    Shortcut {
        enabled: reconnecting
        sequences: [StandardKey.Cancel]
        onActivated: cancelReconnection()
    }

    Loader {
        id: streamLoader
        active: false
        asynchronous: true

        onLoaded: {
            if (cancelled) {
                return
            }

            // Set the hint text. We do this here rather than
            // in the hintText control itself to synchronize
            // with Session.exec() which requires no concurrent
            // gamepad usage.
            hintText.text = SdlGamepadKeyNavigation.getConnectedGamepads() > 0 ?
                        qsTr("To come back to the Mac: Start + Select + L1 + R1") : qsTr("To come back to the Mac: Ctrl + Option + Shift + Q")

            // Stop GUI gamepad usage now
            SdlGamepadKeyNavigation.disable()

            // Initialize the session and probe for host/client capabilities
            if (!session.initialize(window)) {
                sessionFinished(0);
                return;
            }

            // This spinner is shown only after session.initialize() has completed
            // to prevent active animations from running during decoder probing,
            // which causes re-entrant event loop livelocks with libdecor-gtk.
            stageSpinner.visible = true

            // Don't wait unless we have toasts to display
            startSessionTimer.interval = 0

            // Display the toasts together in a vertical centered arrangement
            var yOffset = 0
            for (var i = 0; i < session.launchWarnings.length; i++) {
                var text = session.launchWarnings[i]
                console.warn(text)

                // Show the tooltip for 3 seconds
                var toast = Qt.createQmlObject('import QtQuick.Controls 2.2; ToolTip {}', parent, '')
                toast.timeout = 3000
                toast.text = text
                toast.y += yOffset
                toast.visible = true

                // Offset the next toast below the previous one
                yOffset = toast.y + toast.padding + toast.height

                // Allow an extra 500 ms for the tooltip's fade-out animation to finish
                startSessionTimer.interval = toast.timeout + 500;
            }

            // Start the timer to wait for toasts (or start the session immediately)
            startSessionTimer.start()
        }

        sourceComponent: Item {}
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.deep
    }

    Column {
        anchors.centerIn: parent
        spacing: 22

        // A sweeping line of light, like a screen turning on
        Rectangle {
            id: stageSpinner
            visible: false
            width: 260
            height: 3
            radius: 1.5
            color: Theme.line
            clip: true
            anchors.horizontalCenter: parent.horizontalCenter

            Rectangle {
                id: sweep
                width: 90
                height: parent.height
                radius: 1.5
                color: Theme.lit
                NumberAnimation on x {
                    running: stageSpinner.visible
                    loops: Animation.Infinite
                    from: -90
                    to: 260
                    duration: 1100
                    easing.type: Easing.InOutQuad
                }
            }
        }

        Text {
            textFormat: Text.PlainText
            id: stageLabel
            anchors.horizontalCenter: parent.horizontalCenter
            text: stageText
            color: Theme.text
            font.pixelSize: 24
            font.weight: Font.DemiBold
        }

        // No forced focus: the user may have been typing when the connection dropped
        PillButton {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: reconnecting
            enabled: !cancelled
            text: qsTr("Cancel")
            onClicked: cancelReconnection()
        }
    }

    Text {
        textFormat: Text.PlainText
        id: hintText
        color: Theme.muted
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 50
        anchors.horizontalCenter: parent.horizontalCenter
        font.pixelSize: 15
        verticalAlignment: Text.AlignVCenter

        wrapMode: Text.Wrap
    }
}
