import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window

import FreeboxWaker 1.0
import MacDesk 1.0
import StreamingPreferences 1.0
import SystemProperties 1.0
import Updater 1.0

Item {
    id: settingsPage
    objectName: qsTr("Settings")

    property int section: 0
    readonly property var sections: [qsTr("Picture"), qsTr("Sound"), qsTr("Keyboard and mouse"), qsTr("Controllers"), qsTr("Wake-up"), qsTr("Notch"), qsTr("App")]

    StackView.onActivated: sectionList.itemAt(section).forceActiveFocus()
    StackView.onDeactivating: StreamingPreferences.save()

    function setSize(width, height, matchDisplay) {
        StreamingPreferences.matchDisplay = matchDisplay
        if (width > 0) {
            StreamingPreferences.width = width
            StreamingPreferences.height = height
        }
        StreamingPreferences.save()
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 28
        anchors.rightMargin: 28
        spacing: 36

        Column {
            Layout.preferredWidth: 180
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 12
            spacing: 2

            Repeater {
                id: sectionList
                model: settingsPage.sections

                T.AbstractButton {
                    id: entry
                    required property string modelData
                    required property int index
                    readonly property bool current: settingsPage.section === index

                    width: 180
                    height: 38
                    hoverEnabled: true
                    activeFocusOnTab: true
                    onClicked: {
                        settingsPage.section = index
                        scroller.contentY = 0
                    }
                    Keys.onReturnPressed: clicked()
                    Keys.onDownPressed: if (index < sectionList.count - 1) sectionList.itemAt(index + 1).forceActiveFocus(Qt.TabFocusReason)
                    Keys.onUpPressed: if (index > 0) sectionList.itemAt(index - 1).forceActiveFocus(Qt.TabFocusReason)

                    contentItem: Text {
                        textFormat: Text.PlainText
                        leftPadding: 14
                        text: entry.modelData
                        color: entry.current || entry.hovered ? Theme.text : Theme.muted
                        font.pixelSize: 14
                        font.weight: entry.current ? Font.DemiBold : Font.Normal
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: 9
                        color: entry.current ? Theme.raised : "transparent"
                        border.width: entry.visualFocus ? 2 : 0
                        border.color: Theme.lit
                    }
                }
            }
        }

        Flickable {
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredWidth: 680
            Layout.maximumWidth: 680
            contentHeight: pages.height + 40
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            StackLayout {
                id: pages
                width: scroller.width - 14
                height: children[currentIndex].implicitHeight
                currentIndex: settingsPage.section

                // Picture
                ColumnLayout {
                    spacing: 0
                    SettingChoice {
                        id: sizeChoice
                        property rect full: Qt.rect(0, 0, 0, 0)
                        property rect safe: Qt.rect(0, 0, 0, 0)
                        text: qsTr("Picture size")
                        hint: StreamingPreferences.matchDisplay
                              ? qsTr("One Windows pixel for each pixel of the screen where Blackglass is (%1 × %2)").arg(full.width).arg(full.height)
                              : StreamingPreferences.width + " × " + StreamingPreferences.height
                        options: {
                            var list = [{ "text": qsTr("Whole screen"), "value": "match" }]
                            if (full.width > 0 && full.height !== safe.height) {
                                list.push({ "text": qsTr("Below the notch"), "value": "safe" })
                            }
                            list.push({ "text": "1440p", "value": "1440" }, { "text": "1080p", "value": "1080" })
                            return list
                        }
                        value: {
                            if (StreamingPreferences.matchDisplay) return "match"
                            if (StreamingPreferences.width === safe.width && StreamingPreferences.height === safe.height) return "safe"
                            return String(StreamingPreferences.height)
                        }
                        onPicked: function(value) {
                            if (value === "match") settingsPage.setSize(full.width, full.height, true)
                            else if (value === "safe") settingsPage.setSize(safe.width, safe.height, false)
                            else if (value === "1440") settingsPage.setSize(2560, 1440, false)
                            else settingsPage.setSize(1920, 1080, false)
                        }
                        // The screen where Blackglass is
                        readonly property string screenKey: [Screen.name, Screen.virtualX, Screen.virtualY, Screen.width, Screen.height].join(" ")
                        function measure() {
                            SystemProperties.refreshDisplays()
                            var screen = SystemProperties.screenAt(Screen.virtualX, Screen.virtualY)
                            full = SystemProperties.getNativeResolution(screen)
                            safe = SystemProperties.getSafeAreaResolution(screen)
                        }
                        onScreenKeyChanged: measure()
                        Component.onCompleted: measure()
                    }
                    SettingChoice {
                        text: qsTr("Frames per second")
                        hint: qsTr("More looks smoother if both your screens can follow.")
                        pref: "fps"
                        options: [{ "text": "30", "value": 30 }, { "text": "60", "value": 60 }, { "text": "120", "value": 120 }]
                    }

                    Item {
                        Layout.fillWidth: true
                        implicitHeight: 96
                        Text {
                            textFormat: Text.PlainText
                            y: 14
                            text: qsTr("Bitrate")
                            color: Theme.text
                            font.pixelSize: 15
                        }
                        Text {
                            textFormat: Text.PlainText
                            y: 14
                            anchors.right: parent.right
                            text: qsTr("%1 Mbps").arg(Math.round(bitrate.value))
                            color: Theme.text
                            font.pixelSize: 15
                            font.features: { "tnum": 1 }
                        }
                        Text {
                            textFormat: Text.PlainText
                            y: 36
                            width: parent.width
                            text: qsTr("Lower it if the picture stutters.")
                            color: Theme.muted
                            font.pixelSize: 13
                        }
                        Slider {
                            id: bitrate
                            y: 54
                            width: parent.width
                            from: 5
                            to: 150
                            stepSize: 5
                            snapMode: Slider.SnapAlways
                            value: StreamingPreferences.bitrateKbps / 1000
                            onMoved: {
                                StreamingPreferences.autoAdjustBitrate = false
                                StreamingPreferences.bitrateKbps = Math.round(value) * 1000
                            }
                            onPressedChanged: if (!pressed) StreamingPreferences.save()
                        }
                        Rectangle {
                            width: parent.width
                            height: 1
                            anchors.bottom: parent.bottom
                            color: Theme.raised
                        }
                    }

                    SettingToggle {
                        text: qsTr("Lighter away from home")
                        hint: qsTr("Through a VPN or another network, the picture gets lighter by itself. What you change then in the notch only counts for away.")
                        pref: "lighterAway"
                    }
                    SettingToggle {
                        text: qsTr("Sharp text (4:4:4)")
                        hint: qsTr("Keeps every color. Great for reading and coding, needs more bitrate.")
                        pref: "enableYUV444"
                    }
                    SettingChoice {
                        text: qsTr("Codec")
                        pref: "videoCodecConfig"
                        options: [
                            { "text": qsTr("Auto"), "value": StreamingPreferences.VCC_AUTO },
                            { "text": "HEVC", "value": StreamingPreferences.VCC_FORCE_HEVC },
                            { "text": "AV1", "value": StreamingPreferences.VCC_FORCE_AV1 },
                            { "text": "H.264", "value": StreamingPreferences.VCC_FORCE_H264 }
                        ]
                    }
                    SettingToggle {
                        text: "HDR"
                        hint: SystemProperties.supportsHdr ? qsTr("Only useful if HDR is turned on in Windows too.")
                                                           : qsTr("This screen does not support it.")
                        pref: "enableHdr"
                        enabled: SystemProperties.supportsHdr
                    }
                    SettingToggle {
                        text: qsTr("Vertical sync")
                        hint: qsTr("Prevents screen tearing.")
                        pref: "enableVsync"
                    }
                    SettingToggle {
                        // No effect with Metal, which already follows the screen
                        visible: Qt.platform.os !== "osx"
                        text: qsTr("Smooth the frames")
                        hint: qsTr("Fewer micro-stutters, with a tiny bit of extra delay.")
                        pref: "framePacing"
                        enabled: StreamingPreferences.enableVsync
                    }
                    SettingChoice {
                        visible: Qt.platform.os === "osx"
                        text: qsTr("Renderer")
                        hint: qsTr("Metal is the smoothest. Vulkan is the fallback.")
                        pref: "rendererSelection"
                        options: [
                            { "text": "Metal", "value": StreamingPreferences.RS_AUTO },
                            { "text": "Vulkan", "value": StreamingPreferences.RS_VULKAN }
                        ]
                    }
                    SettingChoice {
                        text: qsTr("Display")
                        pref: "windowMode"
                        options: [
                            { "text": qsTr("Full screen"), "value": StreamingPreferences.WM_FULLSCREEN_DESKTOP },
                            { "text": qsTr("Window"), "value": StreamingPreferences.WM_WINDOWED }
                        ]
                    }
                    SettingToggle {
                        text: qsTr("Show performance")
                        hint: qsTr("Latency, bitrate and lost frames on top of the picture.")
                        pref: "showPerformanceOverlay"
                    }
                }

                // Sound
                ColumnLayout {
                    spacing: 0
                    SettingChoice {
                        text: qsTr("Audio output")
                        pref: "audioConfig"
                        options: [
                            { "text": qsTr("Stereo"), "value": StreamingPreferences.AC_STEREO },
                            { "text": "5.1", "value": StreamingPreferences.AC_51_SURROUND },
                            { "text": "7.1", "value": StreamingPreferences.AC_71_SURROUND }
                        ]
                    }
                    SettingToggle {
                        text: qsTr("Also play sound on the PC")
                        pref: "playAudioOnHost"
                    }
                    SettingToggle {
                        text: qsTr("Mute when I switch windows")
                        pref: "muteOnFocusLoss"
                    }
                }

                // Keyboard and mouse
                ColumnLayout {
                    spacing: 0
                    SettingToggle {
                        text: qsTr("Desktop mouse")
                        hint: qsTr("The cursor moves in and out freely. Turn it off for most games.")
                        pref: "absoluteMouseMode"
                    }
                    SettingToggle {
                        text: qsTr("Switch to Game mode automatically")
                        hint: qsTr("When a game fills the PC screen, then back to the desktop when you leave it.")
                        pref: "autoGameMode"
                    }
                    SettingToggle {
                        text: qsTr("Shared clipboard")
                        hint: qsTr("Copy on one side, paste on the other: text and pictures. Passwords marked as secret stay put.")
                        pref: "sharedClipboard"
                    }
                    SettingToggle {
                        text: qsTr("Virtual USB mouse in games")
                        hint: qsTr("For games that ignore the mouse. Keep it off with anti-cheat, which can detect it. Applies to the next connection.")
                        pref: "usbMouse"
                    }
                    SettingToggle {
                        visible: Qt.platform.os === "osx"
                        text: qsTr("Mac shortcuts in Windows")
                        hint: qsTr("Cmd + C, V, A or Z, just like on the Mac. In Game mode, keys stay as they are.")
                        pref: "macShortcuts"
                    }
                    SettingToggle {
                        id: gestures
                        // Looked at again when coming back from System Settings
                        property bool taken: MacDesk.threeFingersTaken()
                        visible: Qt.platform.os === "osx"
                        text: qsTr("Trackpad gestures in Windows")
                        hint: qsTr("Three fingers up: all windows. Down: the desktop. Sideways: the next desktop. Pinch: zoom.")
                        pref: "trackpadGestures"
                        Connections {
                            target: Qt.application
                            function onStateChanged() { gestures.taken = MacDesk.threeFingersTaken() }
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: gestures.visible && gestures.on && gestures.taken
                        Layout.fillWidth: true
                        Layout.topMargin: 12
                        text: qsTr("For now, macOS keeps three fingers for itself. In the Trackpad settings, More Gestures, choose four fingers for Mission Control and for full screen apps.")
                        color: Theme.muted
                        font.pixelSize: 13
                        wrapMode: Text.Wrap
                    }
                    PillButton {
                        visible: gestures.visible && gestures.on && gestures.taken
                        Layout.topMargin: 10
                        Layout.bottomMargin: 12
                        text: qsTr("Open the Trackpad settings")
                        onClicked: MacDesk.openTrackpadSettings()
                    }
                    SettingChoice {
                        text: qsTr("Send system shortcuts to Windows")
                        hint: qsTr("Cmd + Tab, for example. macOS will ask for Accessibility access.")
                        pref: "captureSysKeysMode"
                        options: [
                            { "text": qsTr("Never"), "value": StreamingPreferences.CSK_OFF },
                            { "text": qsTr("Full screen"), "value": StreamingPreferences.CSK_FULLSCREEN },
                            { "text": qsTr("Always"), "value": StreamingPreferences.CSK_ALWAYS }
                        ]
                    }
                    SettingToggle {
                        text: qsTr("Reverse scrolling")
                        pref: "reverseScrollDirection"
                    }
                    SettingToggle {
                        text: qsTr("Swap left and right click")
                        pref: "swapMouseButtons"
                    }
                }

                // Controllers
                ColumnLayout {
                    spacing: 0
                    SettingToggle {
                        text: qsTr("Several controllers")
                        pref: "multiController"
                    }
                    SettingToggle {
                        text: qsTr("Swap A/B and X/Y")
                        hint: qsTr("For Nintendo controllers.")
                        pref: "swapFaceButtons"
                    }
                    SettingToggle {
                        text: qsTr("Hold Start to drive the mouse")
                        pref: "gamepadMouse"
                    }
                    SettingToggle {
                        text: qsTr("Use the controller in the background too")
                        pref: "backgroundGamepad"
                    }
                }

                // Wake
                ColumnLayout {
                    spacing: 18
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        Layout.topMargin: 14
                        text: qsTr("At home, the Mac wakes the PC directly. Away from home, something that stays on at your place has to send the signal.")
                        color: Theme.text
                        font.pixelSize: 15
                        lineHeight: 1.3
                        wrapMode: Text.Wrap
                    }
                    SettingChoice {
                        text: qsTr("When I am away from home")
                        pref: "remoteWake"
                        options: [
                            { "text": qsTr("Nothing"), "value": StreamingPreferences.RW_NONE },
                            { "text": "Freebox", "value": StreamingPreferences.RW_FREEBOX },
                            { "text": qsTr("Web link"), "value": StreamingPreferences.RW_LINK }
                        ]
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: StreamingPreferences.remoteWake !== StreamingPreferences.RW_NONE
                        Layout.fillWidth: true
                        text: StreamingPreferences.remoteWake === StreamingPreferences.RW_FREEBOX
                              ? qsTr("Link it once, from home. Away from home, it answers through your VPN.")
                              : qsTr("Blackglass opens this link to wake the PC: Home Assistant, UpSnap or your own server. {mac} is replaced by the address of its network card.")
                        color: Theme.muted
                        font.pixelSize: 14
                        wrapMode: Text.Wrap
                    }
                    TextField {
                        visible: StreamingPreferences.remoteWake === StreamingPreferences.RW_LINK
                        Layout.fillWidth: true
                        placeholderText: "https://home.example/api/webhook/wake-pc"
                        text: StreamingPreferences.wakeLink
                        onEditingFinished: {
                            StreamingPreferences.wakeLink = text.trim()
                            StreamingPreferences.save()
                        }
                    }
                    Text {
                        visible: StreamingPreferences.remoteWake === StreamingPreferences.RW_FREEBOX
                        textFormat: Text.PlainText
                        id: freeboxState
                        property string error
                        Layout.fillWidth: true
                        color: error !== "" ? Theme.danger : Theme.muted
                        font.pixelSize: 14
                        wrapMode: Text.Wrap
                        text: FreeboxWaker.linking ? qsTr("Go to your Freebox and accept the request on its screen.")
                              : error !== "" ? error
                              : FreeboxWaker.linked ? qsTr("Freebox linked.") : qsTr("Freebox not linked.")
                    }
                    PillButton {
                        visible: StreamingPreferences.remoteWake === StreamingPreferences.RW_FREEBOX
                        text: FreeboxWaker.linking ? qsTr("Waiting…") : FreeboxWaker.linked ? qsTr("Forget the Freebox") : qsTr("Link my Freebox")
                        enabled: !FreeboxWaker.linking
                        onClicked: {
                            freeboxState.error = ""
                            if (FreeboxWaker.linked) {
                                FreeboxWaker.unlink()
                            } else {
                                FreeboxWaker.link()
                            }
                        }
                    }
                    Connections {
                        target: FreeboxWaker
                        function onFailed(message) { freeboxState.error = message }
                    }
                }

                // Notch
                ColumnLayout {
                    spacing: 0
                    SettingToggle {
                        text: qsTr("Music playing on the PC")
                        hint: qsTr("Its cover beside the notch, and its buttons in the menu.")
                        pref: "pcMusic"
                    }
                    SettingToggle {
                        text: qsTr("Windows notifications")
                        hint: qsTr("They drop from the notch, even over a game. When you look elsewhere, the Mac shows them.")
                        pref: "pcNotifications"
                    }
                    SettingToggle {
                        text: qsTr("Tell me when it is finished")
                        hint: qsTr("A download, a game that installs, a long render.")
                        pref: "pcFinished"
                    }
                    SettingToggle {
                        text: qsTr("Clips of my games")
                        hint: qsTr("In Game mode, the last 30 seconds stay in memory. Cmd + Control + C saves them in Movies.")
                        pref: "gameClips"
                    }
                }

                // Application
                ColumnLayout {
                    spacing: 0
                    SettingChoice {
                        text: qsTr("Language")
                        pref: "language"
                        padding: 16
                        // Each language carries its own name, so it can be found even when lost
                        options: [
                            { "text": qsTr("Auto"), "value": StreamingPreferences.LANG_AUTO },
                            { "text": "English", "value": StreamingPreferences.LANG_EN },
                            { "text": "Français", "value": StreamingPreferences.LANG_FR },
                            { "text": "Español", "value": StreamingPreferences.LANG_ES },
                            { "text": "Deutsch", "value": StreamingPreferences.LANG_DE },
                            { "text": "Italiano", "value": StreamingPreferences.LANG_IT },
                            { "text": "Português", "value": StreamingPreferences.LANG_PT_BR }
                        ]
                        onPicked: StreamingPreferences.retranslate()
                    }
                    SettingToggle {
                        visible: Qt.platform.os === "osx"
                        text: qsTr("Blackglass in the menu bar")
                        hint: qsTr("See whether the PC is on, wake it or open it from the top of the Mac. Closing the window keeps the app there.")
                        pref: "menuBarIcon"
                    }
                    SettingToggle {
                        visible: Qt.platform.os === "osx"
                        text: qsTr("Open when the Mac starts")
                        hint: qsTr("Quietly, in the menu bar.")
                        enabled: StreamingPreferences.menuBarIcon || on
                        on: MacDesk.openAtLogin
                        guard: function() { MacDesk.openAtLogin = !MacDesk.openAtLogin }
                    }
                    SettingToggle {
                        visible: Qt.platform.os === "osx"
                        text: qsTr("Touch ID to open the PC")
                        hint: MacDesk.canAuthenticate ? qsTr("Or the password of the Mac.") : qsTr("This Mac has neither Touch ID nor a password.")
                        enabled: MacDesk.canAuthenticate
                        pref: "touchId"
                        // Turning it off takes a finger too
                        guard: function(change) { window.unlock(qsTr("change this setting"), change) }
                    }
                    SettingToggle {
                        text: qsTr("Lock Windows when I leave")
                        hint: qsTr("Also a minute after the connection is lost. Windows then asks for its password or PIN.")
                        pref: "lockOnLeave"
                    }
                    SettingToggle {
                        text: qsTr("Match the PC resolution")
                        hint: qsTr("Needed for a pixel-perfect picture.")
                        pref: "gameOptimizations"
                    }
                    SettingToggle {
                        text: qsTr("Close the session when I leave")
                        hint: qsTr("Turns the PC screens back on when you disconnect.")
                        pref: "quitAppAfter"
                    }
                    SettingToggle {
                        text: qsTr("Look for PCs on the network")
                        hint: qsTr("Applies the next time you open the app.")
                        pref: "enableMdns"
                    }
                    SettingToggle {
                        text: qsTr("Keep the Mac awake while connected")
                        pref: "keepAwake"
                    }
                    SettingToggle {
                        text: qsTr("Warn me when the connection is poor")
                        pref: "connectionWarnings"
                    }
                    SettingChoice {
                        text: qsTr("Video decoding")
                        pref: "videoDecoderSelection"
                        options: [
                            { "text": qsTr("Auto"), "value": StreamingPreferences.VDS_AUTO },
                            { "text": qsTr("Hardware"), "value": StreamingPreferences.VDS_FORCE_HARDWARE },
                            { "text": qsTr("Software"), "value": StreamingPreferences.VDS_FORCE_SOFTWARE }
                        ]
                    }
                    SettingToggle {
                        visible: Qt.platform.os === "osx"
                        text: qsTr("Tell me about new versions")
                        hint: qsTr("Asks GitHub once a day. Nothing is installed without your click.")
                        pref: "checkUpdates"
                    }
                    RowLayout {
                        visible: Qt.platform.os === "osx"
                        Layout.topMargin: 20
                        spacing: 16
                        PillButton {
                            enabled: Updater.state !== Updater.Checking
                            glyph: "update"
                            text: Updater.available ? qsTr("Update") : qsTr("Look for a new version")
                            onClicked: Updater.available ? window.showUpdate() : Updater.check(true)
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: Updater.state === Updater.Checking ? qsTr("Looking…")
                                : Updater.available ? "Blackglass " + Updater.version
                                : Updater.state === Updater.UpToDate ? qsTr("You have the latest version.")
                                : Updater.problem === Updater.Offline ? qsTr("GitHub does not answer. Try again later.")
                                : Updater.problem === Updater.Forged ? qsTr("The answer could not be verified. Try again later.") : ""
                            color: Updater.problem === Updater.None ? Theme.muted : Theme.standby
                            font.pixelSize: 13
                            wrapMode: Text.Wrap
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.topMargin: 20
                        Layout.fillWidth: true
                        text: qsTr("%1, based on Moonlight (GPL v3 license)").arg("Blackglass " + SystemProperties.versionString)
                        color: Theme.muted
                        font.pixelSize: 13
                        wrapMode: Text.Wrap
                    }
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
        }
    }
}
