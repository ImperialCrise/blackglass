import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Controls.Material

import ComputerManager 1.0
import MacDesk 1.0
import StreamingPreferences 1.0
import SystemProperties 1.0
import SdlGamepadKeyNavigation 1.0
import Updater 1.0

ApplicationWindow {
    property bool pollingActive: false

    // Set by SettingsView to force the back operation to pop all
    // pages except the initial view. This is required when doing
    // a retranslate() because AppView breaks for some reason.
    property bool clearOnBack: false

    id: window
    width: 1040
    height: 720
    minimumWidth: 820
    minimumHeight: 600
    // In subpages, the Back button takes the title's place next to the macOS buttons
    title: SystemProperties.isDarwin && stackView.depth > 1 ? " " : "Blackglass"
    color: Theme.deep

    // The macOS title bar blends into the interface
    flags: SystemProperties.isDarwin ? Qt.Window | Qt.ExpandedClientAreaHint | Qt.NoTitleBarBackgroundHint : Qt.Window

    Material.theme: Material.Dark
    Material.accent: Theme.lit
    Material.background: Theme.ink
    Material.foreground: Theme.text

    // This function runs prior to creation of the initial StackView item
    function doEarlyInit() {
        SdlGamepadKeyNavigation.enable()
    }

    // Closed by hand, while the menu bar keeps the app
    property bool putAway: false
    readonly property var menuBarItem: menuBar.item
    readonly property bool staysInMenuBar: SystemProperties.isDarwin && isGuiLaunch && StreamingPreferences.menuBarIcon
    readonly property bool streaming: stackView.currentItem instanceof StreamSegue

    onClosing: function(close) {
        if (staysInMenuBar && !MacDesk.quitting && !streaming) {
            close.accepted = false
            putAway = true
            window.hide()
        }
    }

    function comeBack() {
        putAway = false
        window.show()
        window.raise()
        window.requestActivate()
    }

    // A click on the Dock
    Connections {
        target: Qt.application
        enabled: window.putAway && !loginDelay.running
        function onStateChanged() {
            if (Qt.application.state === Qt.ApplicationActive) {
                window.comeBack()
            }
        }
    }

    // macOS makes the app active as it opens it: that is not someone asking for it
    Timer { id: loginDelay; interval: 6000 }

    Loader {
        id: menuBar
        active: window.staysInMenuBar
        source: "MenuBar.qml"
        onLoaded: {
            item.home = Qt.binding(function() { return stackView.depth > 0 ? stackView.get(0) : null })
            item.visible = Qt.binding(function() { return !window.streaming })
        }
        Connections {
            target: menuBar.item
            function onShowWanted() { window.comeBack() }
            // Connecting starts from the first page, whatever was left open
            function onHomeWanted() {
                window.comeBack()
                if (stackView.depth > 1) {
                    stackView.pop(null, StackView.Immediate)
                }
            }
            // The PC is only watched while someone looks
            function onOpened() {
                menuBarRest.stop()
                if (!window.pollingActive) {
                    ComputerManager.startPolling()
                    window.pollingActive = true
                }
            }
            function onClosed() { menuBarRest.restart() }
        }
    }

    Timer {
        id: menuBarRest
        interval: 3000
        onTriggered: {
            if (!window.visible && window.pollingActive && !window.streaming) {
                ComputerManager.stopPollingAsync()
                window.pollingActive = false
            }
        }
    }

    // Touch ID or the password of the Mac, if asked for in the settings. then() is only called if it is really the user.
    property var afterUnlock: null
    function unlock(reason, then) {
        if (!StreamingPreferences.touchId || !MacDesk.canAuthenticate) {
            then()
            return
        }
        var asking = afterUnlock !== null
        afterUnlock = then
        if (!asking) {
            MacDesk.authenticate(reason)
        }
    }

    Connections {
        target: MacDesk
        function onAuthenticated(allowed) {
            var then = window.afterUnlock
            window.afterUnlock = null
            if (allowed && then) {
                then()
            }
        }
    }

    Component.onCompleted: {
        // Show the window according to the user's preferences
        if (staysInMenuBar && MacDesk.openedByLogin) {
            putAway = true
            loginDelay.start()
        }
        else if (SystemProperties.hasDesktopEnvironment) {
            if (StreamingPreferences.uiDisplayMode == StreamingPreferences.UI_MAXIMIZED) {
                window.showMaximized()
            }
            else if (StreamingPreferences.uiDisplayMode == StreamingPreferences.UI_FULLSCREEN) {
                window.showFullScreen()
            }
            else {
                window.show()
            }
        } else {
            window.showFullScreen()
        }

        if (isGuiLaunch) {
            // Display any modal dialogs for configuration warnings
            if (StreamingPreferences.configurationWarnings) {
                if (SystemProperties.isWow64) {
                    wow64Dialog.open()
                }

                // Hardware acceleration and unmapped gamepads are checked asynchronously
                SystemProperties.hasHardwareAccelerationChanged.connect(hasHardwareAccelerationChanged)
                SystemProperties.unmappedGamepadsChanged.connect(hasUnmappedGamepadsChanged)
            }

            // We still need to load the remaining properties even if config warnings are disabled,
            // since some of them are used by the SettingsView to enable/disable certain options.
            SystemProperties.startAsyncLoad()
        }
    }

    function hasHardwareAccelerationChanged() {
        if (!SystemProperties.hasHardwareAcceleration && StreamingPreferences.videoDecoderSelection !== StreamingPreferences.VDS_FORCE_SOFTWARE) {
            noHwDecoderDialog.open()
        }
    }

    function hasUnmappedGamepadsChanged() {
        if (SystemProperties.unmappedGamepads) {
            unmappedGamepadDialog.unmappedGamepads = SystemProperties.unmappedGamepads
            unmappedGamepadDialog.open()
        }
    }

    // It would be better to use TextMetrics here, but it always lays out
    // the text slightly more compactly than real Text does in ToolTip,
    // causing unexpected line breaks to be inserted
    Text {
        textFormat: Text.PlainText
        id: tooltipTextLayoutHelper
        visible: false
        font: ToolTip.toolTip.font
        text: ToolTip.toolTip.text
    }

    // This configures the maximum width of the singleton attached QML ToolTip. If left unconstrained,
    // it will never insert a line break and just extend on forever.
    ToolTip.toolTip.contentWidth: Math.min(tooltipTextLayoutHelper.width, 400)

    function showUpdate() { updateCard.open() }

    function goBack() {
        if (stackView.busy) {
            return
        }

        if (clearOnBack) {
            // Pop all items except the first one
            stackView.pop(null)
            clearOnBack = false
        }
        else {
            stackView.pop()
        }
    }

    StackView {
        id: stackView
        anchors.fill: parent
        focus: true

        Component.onCompleted: {
            // Perform our early initialization before constructing
            // the initial view and pushing it to the StackView
            doEarlyInit()
            push(initialView)
        }

        onCurrentItemChanged: {
            // Ensure focus travels to the next view when going back
            if (currentItem) {
                currentItem.forceActiveFocus()
            }
        }

        Keys.onEscapePressed: {
            if (!toolBar.visible || stackView.busy) {
                return
            }

            if (depth > 1) {
                goBack()
            }
            else {
                window.close()
            }
        }

        Keys.onBackPressed: {
            if (!toolBar.visible || stackView.busy) {
                return
            }

            if (depth > 1) {
                goBack()
            }
            else {
                window.close()
            }
        }

        Keys.onMenuPressed: {
            settingsButton.activate()
        }

        // This is a keypress we've reserved for letting the
        // SdlGamepadKeyNavigation object tell us to show settings
        // when Menu is consumed by a focused control.
        Keys.onHangupPressed: {
            settingsButton.activate()
        }
    }

    // This timer keeps us polling for 5 minutes of inactivity
    // to allow the user to work with Moonlight on a second display
    // while dealing with configuration issues. This will ensure
    // machines come online even if the input focus isn't on Moonlight.
    Timer {
        id: inactivityTimer
        interval: 5 * 60000
        onTriggered: {
            if (!active && pollingActive) {
                ComputerManager.stopPollingAsync()
                pollingActive = false
            }
        }
    }

    onVisibleChanged: {
        // Polling is only managed from the window for a normal GUI launch;
        // CLI commands (stream/quit/pair) manage it via the ComputerSeeker.
        if (isGuiLaunch) {
            // When we become invisible while streaming is going on,
            // stop polling immediately.
            if (!visible) {
                inactivityTimer.stop()

                if (pollingActive) {
                    ComputerManager.stopPollingAsync()
                    pollingActive = false
                }
            }
            else if (active) {
                // When we become visible and active again, start polling
                inactivityTimer.stop()

                // Restart polling if it was stopped
                if (!pollingActive) {
                    ComputerManager.startPolling()
                    pollingActive = true
                }
            }
        }

        // Poll for gamepad input only when the window is in focus
        SdlGamepadKeyNavigation.notifyWindowFocus(visible && active)
    }

    onActiveChanged: {
        // Polling is only managed from the window for a normal GUI launch;
        // CLI commands (stream/quit/pair) manage it via the ComputerSeeker.
        if (isGuiLaunch) {
            if (active) {
                // Stop the inactivity timer
                inactivityTimer.stop()

                // Restart polling if it was stopped
                if (!pollingActive) {
                    ComputerManager.startPolling()
                    pollingActive = true
                }
            }
            else {
                // Start the inactivity timer to stop polling
                // if focus does not return within a few minutes.
                inactivityTimer.restart()
            }
        }

        // Poll for gamepad input only when the window is in focus
        SdlGamepadKeyNavigation.notifyWindowFocus(visible && active)
    }

    function navigateTo(url, objectType)
    {
        if (stackView.busy) {
            return
        }

        var existingItem = stackView.find(function(item, index) {
            return item instanceof objectType
        })

        if (existingItem !== null) {
            // Pop to the existing item
            stackView.pop(existingItem)
        }
        else {
            // Create a new item
            stackView.push(url)
        }
    }

    header: Item {
        id: toolBar
        implicitHeight: 52

        // Lets the window be moved by its bar, since the macOS one is transparent
        DragHandler {
            target: null
            onActiveChanged: if (active) window.startSystemMove()
        }

        Text {
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: stackView.currentItem ? stackView.currentItem.objectName : ""
            color: Theme.text
            font.pixelSize: 15
            font.weight: Font.DemiBold
        }

        PillButton {
            id: backButton
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            // The three macOS buttons take up the left of the bar
            anchors.leftMargin: SystemProperties.isDarwin ? 88 : 16
            visible: stackView.depth > 1
            glyph: "back"
            text: qsTr("Back")
            onClicked: goBack()
        }

        Row {
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: 16
            spacing: 8

            UpdatePill {
                visible: Updater.available && stackView.currentItem instanceof PcView
                onClicked: updateCard.open()
            }

            PillButton {
                id: addPcButton
                visible: stackView.currentItem instanceof PcView
                glyph: "plus"
                text: qsTr("Add a PC")
                onClicked: addPcDialog.open()

                Shortcut {
                    enabled: addPcButton.visible
                    sequences: [StandardKey.New]
                    onActivated: addPcDialog.open()
                }
            }

            PillButton {
                id: settingsButton
                visible: !(stackView.currentItem instanceof SettingsView)
                glyph: "settings"
                text: qsTr("Settings")
                onClicked: activate()

                function activate() {
                    if (visible) {
                        navigateTo(Qt.resolvedUrl("SettingsView.qml"), SettingsView)
                    }
                }

                Shortcut {
                    enabled: settingsButton.visible && toolBar.visible
                    sequences: [StandardKey.Preferences]
                    onActivated: settingsButton.activate()
                }
            }
        }
    }

    UpdateCard {
        id: updateCard
        streaming: window.streaming
    }

    // Soon after opening, then once a day for an app that stays in the menu bar
    Timer {
        interval: 6000
        running: isGuiLaunch && StreamingPreferences.checkUpdates && !window.streaming
        onTriggered: {
            Updater.check(false)
            interval = 24 * 3600 * 1000
            restart()
        }
    }

    ErrorMessageDialog {
        id: noHwDecoderDialog
        text: qsTr("No functioning hardware accelerated video decoder was detected by Moonlight. " +
                   "Your streaming performance may be severely degraded in this configuration.")
        helpText: qsTr("Click the Help button for more information on solving this problem.")
        helpUrl: "https://github.com/moonlight-stream/moonlight-docs/wiki/Fixing-Hardware-Decoding-Problems"
    }

    NavigableMessageDialog {
        id: wow64Dialog
        standardButtons: Dialog.Ok | Dialog.Cancel
        text: qsTr("This version of Moonlight isn't optimized for your PC. Please download the '%1' version of Moonlight for the best streaming performance.").arg(SystemProperties.friendlyNativeArchName)
        onAccepted: {
            Qt.openUrlExternally("https://github.com/moonlight-stream/moonlight-qt/releases");
        }
    }

    ErrorMessageDialog {
        id: unmappedGamepadDialog
        property string unmappedGamepads : ""
        text: qsTr("Moonlight detected gamepads without a mapping:") + "\n" + unmappedGamepads
        helpTextSeparator: "\n\n"
        helpText: qsTr("Click the Help button for information on how to map your gamepads.")
        helpUrl: "https://github.com/moonlight-stream/moonlight-docs/wiki/Gamepad-Mapping"
    }

    // HACK: This belongs in StreamSegue but keeping a dialog around after the parent
    // dies can trigger bugs in Qt 5.12 that cause the app to crash. For now, we will
    // host this dialog in a QML component that is never destroyed.
    //
    // To repro: Start a stream, cut the network connection to trigger the "Connection
    // terminated" dialog, wait until the app grid times out back to the PC grid, then
    // try to dismiss the dialog.
    ErrorMessageDialog {
        id: streamSegueErrorDialog

        property bool quitAfter: false

        onClosed: {
            if (quitAfter) {
                Qt.quit()
            }

            // StreamSegue assumes its dialog will be re-created each time we
            // start streaming, so fake it by wiping out the text each time.
            text = ""
        }
    }

    NavigableDialog {
        id: addPcDialog
        property string label: qsTr("Type your PC's IP address")

        // Address being checked, empty otherwise
        property string pendingAddress: ""

        function refreshOk() {
            var ok = standardButton(Dialog.Ok)
            if (ok) {
                ok.enabled = editText.text.trim() !== ""
            }
        }

        standardButtons: Dialog.Ok | Dialog.Cancel

        onOpened: {
            // Force keyboard focus on the textbox so keyboard navigation works
            editText.forceActiveFocus()
            refreshOk()
        }

        onClosed: {
            editText.clear()
        }

        onAccepted: {
            var address = editText.text.trim()
            if (address) {
                pendingAddress = address
                ComputerManager.addNewHostManually(address)
            }
        }

        ColumnLayout {
            Label {
                text: addPcDialog.label
            }

            TextField {
                id: editText
                Layout.preferredWidth: 300
                placeholderText: qsTr("Example: 192.168.1.20")
                focus: true
                onTextChanged: addPcDialog.refreshOk()

                Keys.onReturnPressed: {
                    if (text.trim()) addPcDialog.accept()
                }

                Keys.onEnterPressed: {
                    if (text.trim()) addPcDialog.accept()
                }
            }
        }
    }
}
