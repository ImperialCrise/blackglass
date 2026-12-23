import QtQuick 2.0
import QtQuick.Controls 2.2

import ComputerManager 1.0
import Session 1.0

Item {
    property string appName
    property var quitRunningAppFn
    property Session nextSession : null
    property string nextAppName : ""

    property string stageText : appName === "Desktop" ? qsTr("Closing the session…") : qsTr("Closing %1…").arg(appName)

    function quitAppCompleted(error)
    {
        // Display a failed dialog if we got an error, and wait for it to close before popping
        if (error !== undefined) {
            nextSession = null
            stageSpinner.visible = false
            errorDialog.text = error
            errorDialog.open()
            console.error(error)
            return
        }

        // If we're supposed to launch another game after this, do so now
        if (nextSession !== null) {
            var sessionToStart = nextSession
            nextSession = null
            var component = Qt.createComponent("StreamSegue.qml")
            stackView.replace(component, {"appName": nextAppName, "session": sessionToStart})
        }
        else {
            // Exit this view
            stackView.pop()
        }
    }

    StackView.onActivated: {
        // Hide the toolbar before we start loading
        toolBar.visible = false

        // Connect the quit completion signal
        ComputerManager.quitAppCompleted.connect(quitAppCompleted)

        // Start the quit operation if requested
        if (quitRunningAppFn) {
            quitRunningAppFn()
        }
    }

    StackView.onDeactivating: {
        // Show the toolbar again
        toolBar.visible = true

        // Disconnect the signal
        ComputerManager.quitAppCompleted.disconnect(quitAppCompleted)
    }

    Column {
        anchors.centerIn: parent
        spacing: 20

        BusyIndicator {
            id: stageSpinner
            anchors.horizontalCenter: parent.horizontalCenter
            running: visible
        }

        Text {
            id: stageLabel
            textFormat: Text.PlainText
            text: stageText
            color: Theme.text
            font.pixelSize: 20
            font.weight: Font.DemiBold
        }
    }

    ErrorMessageDialog {
        id: errorDialog
        onClosed: {
            stackView.pop()
        }
    }
}
