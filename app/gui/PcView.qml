import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

import AppModel 1.0
import ComputerModel 1.0
import ComputerManager 1.0
import FreeboxWaker 1.0
import LinkWaker 1.0
import StreamingPreferences 1.0
import SystemProperties 1.0

// Home screen: one PC in front, a single main action depending on its state. The others wait on each side.
// Before the first connection, the steps left to do take the place of the choices.
FocusScope {
    id: pcView
    objectName: ""
    focus: true

    property ComputerModel computerModel: createModel()
    property AppModel appModel: null
    property int selectedPc: 0
    property bool anyPaired: false
    readonly property bool guided: !anyPaired
    readonly property string guideUrl: "https://github.com/ImperialCrise/blackglass/blob/master/docs/install.md"
    property bool waking: false
    property bool connectAfterWake: false
    property string wakeNote: ""
    property size macPixels: Qt.size(StreamingPreferences.width, StreamingPreferences.height)
    // The window was moved to another screen, or that screen changed
    readonly property string screenKey: [Screen.name, Screen.virtualX, Screen.virtualY, Screen.width, Screen.height].join(" ")
    onScreenKeyChanged: if (StackView.status === StackView.Active) refreshMacPixels()

    readonly property var pc: pcs.count > 0 ? pcs.objectAt(Math.min(selectedPc, pcs.count - 1)) : null
    readonly property string pcUuid: pc ? pc.uuid : ""
    readonly property bool ready: pc !== null && pc.online && pc.paired
    readonly property var desktopApp: findDesktop(apps.count)
    readonly property bool busy: ready && pc.busy

    readonly property int homeKbps: 60000
    readonly property int awayKbps: 25000

    onPcUuidChanged: {
        wakeNote = ""
        loadApps()
    }
    onReadyChanged: {
        if (ready) {
            waking = false
            if (!appModel) {
                loadApps()
            }
            connectIfWoken()
        }
    }
    onDesktopAppChanged: connectIfWoken()

    // Any initialization required for streaming must also exist in CliStartStreamSegue.qml.
    StackView.onActivated: {
        ComputerManager.computerAddCompleted.connect(addComplete)
        refreshMacPixels()
        if (!appModel) {
            loadApps()
        }
        focusMain()
    }

    StackView.onDeactivating: ComputerManager.computerAddCompleted.disconnect(addComplete)

    function focusMain() {
        var screen = screens.itemAt(selectedPc)
        if (screen) {
            screen.focusMain()
        } else {
            addressButton.forceActiveFocus()
        }
    }

    function select(index) {
        if (index < 0 || index >= pcs.count || index === selectedPc) {
            return
        }
        waking = false
        connectAfterWake = false
        selectedPc = index
        memory.lastPc = pcs.objectAt(index).uuid
        focusMain()
    }

    // The list may be rebuilt at any time: the PC in front stays in front
    function refreshList() {
        var paired = false
        for (var i = 0; i < pcs.count; i++) {
            var item = pcs.objectAt(i)
            if (!item) return
            paired = paired || item.paired
            if (item.uuid === memory.lastPc) selectedPc = i
        }
        anyPaired = paired
        if (pcs.count > 0 && selectedPc >= pcs.count) selectedPc = pcs.count - 1
    }

    function createModel() {
        var model = Qt.createQmlObject('import ComputerModel 1.0; ComputerModel {}', pcView, '')
        model.initialize(ComputerManager)
        model.pairingCompleted.connect(pairingComplete)
        model.connectionTestCompleted.connect(testConnectionDialog.connectionTestComplete)
        return model
    }

    function loadApps() {
        var old = appModel
        appModel = null
        if (pcUuid !== "") {
            var model = Qt.createQmlObject('import AppModel 1.0; AppModel {}', pcView, '')
            model.initialize(ComputerManager, pcUuid, false)
            appModel = model
        }
        if (old) {
            old.destroy()
        }
    }

    function findDesktop(count) {
        for (var i = 0; i < count; i++) {
            var app = apps.objectAt(i)
            if (app && app.name.toLowerCase() === "desktop") {
                return app
            }
        }
        return count > 0 ? apps.objectAt(0) : null
    }

    function refreshMacPixels() {
        if (StreamingPreferences.matchDisplay) {
            SystemProperties.refreshDisplays()
            var area = SystemProperties.getNativeResolution(SystemProperties.screenAt(Screen.virtualX, Screen.virtualY))
            if (area.width > 0) {
                StreamingPreferences.width = area.width
                StreamingPreferences.height = area.height
            }
        }
        macPixels = Qt.size(StreamingPreferences.width, StreamingPreferences.height)
    }

    function launch(app) {
        if (pcView.StackView.status !== StackView.Active || !appModel || !app) {
            return
        }

        var runningId = appModel.getRunningAppId()
        if (runningId !== 0 && runningId !== app.appid) {
            quitAppDialog.appName = appModel.getRunningAppName()
            quitAppDialog.nextApp = app
            quitAppDialog.open()
            return
        }

        window.unlock(qsTr("open %1").arg(pc.name), function() { open(app, runningId === app.appid) })
    }

    function open(app, resume) {
        // The PC may have gone while the user was putting a finger on the sensor
        if (pcView.StackView.status !== StackView.Active || !appModel || !app) {
            return
        }
        memory.lastPc = pcUuid
        refreshMacPixels()
        stackView.push(Qt.createComponent("StreamSegue.qml"), {
                           "appName": app.name,
                           "session": appModel.createSessionForApp(app.appid),
                           "isResume": resume
                       })
    }

    function connectIfWoken() {
        if (connectAfterWake && ready && desktopApp) {
            connectAfterWake = false
            launch(runningApp() || desktopApp)
        }
    }

    function runningApp() {
        var id = appModel ? appModel.getRunningAppId() : 0
        for (var i = 0; i < apps.count; i++) {
            if (apps.objectAt(i).appid === id) {
                return apps.objectAt(i)
            }
        }
        return null
    }

    function wake() {
        waking = true
        connectAfterWake = true
        wakeNote = ""
        wakeTimeout.restart()
        // Direct signal at home; away, something left on there sends it for us
        computerModel.wakeComputer(pc.row)
        if (StreamingPreferences.remoteWake === StreamingPreferences.RW_FREEBOX) {
            FreeboxWaker.wake(pc.mac)
        } else if (StreamingPreferences.remoteWake === StreamingPreferences.RW_LINK) {
            LinkWaker.wake(StreamingPreferences.wakeLink, pc.mac)
        }
    }

    function pair() {
        if (pairDialog.pairingInProgress) {
            return
        }
        pairDialog.pin = computerModel.generatePinString()
        computerModel.pairComputer(pc.row, pairDialog.pin)
        pairDialog.open()
    }

    function mainAction() {
        if (!pc) {
            addPcDialog.open()
        } else if (!pc.online) {
            if (pc.wakeable && !waking) {
                wake()
            }
        } else if (!pc.serverSupported) {
            showError(qsTr("The Sunshine version on %1 is not supported. Update it on the PC.").arg(pc.name))
        } else if (!pc.paired) {
            pair()
        } else {
            launch(runningApp() || desktopApp)
        }
    }

    function showError(text) {
        errorDialog.text = text
        errorDialog.open()
    }

    function pairingComplete(error) {
        // The user may already have closed the code window
        if (!pairDialog.pairingInProgress) {
            return
        }
        pairDialog.close()
        if (error !== undefined) {
            showError(error)
        }
    }

    function addComplete(success, detectedPortBlocking) {
        var address = addPcDialog.pendingAddress
        addPcDialog.pendingAddress = ""
        if (!success) {
            showError(detectedPortBlocking
                      ? qsTr("Cannot reach this PC: the network seems to block Sunshine.")
                      : qsTr("Cannot reach %1. Check the address, then check that Blackglass is allowed on the Mac in System Settings, Privacy & Security, Local Network.").arg(address))
        }
    }

    Settings {
        id: memory
        category: "home"
        property string lastPc: ""
    }

    Instantiator {
        id: pcs
        model: computerModel
        onObjectAdded: Qt.callLater(pcView.refreshList)
        onObjectRemoved: Qt.callLater(pcView.refreshList)
        delegate: QtObject {
            readonly property int row: index
            readonly property string uuid: model.uuid
            readonly property string name: model.name
            readonly property string mac: model.mac
            readonly property bool online: model.online
            readonly property bool paired: model.paired
            onPairedChanged: Qt.callLater(pcView.refreshList)
            readonly property bool busy: model.busy
            readonly property bool wakeable: model.wakeable
            readonly property bool unknown: model.statusUnknown
            readonly property bool serverSupported: model.serverSupported
            readonly property string details: model.details
        }
    }

    Instantiator {
        id: apps
        model: pcView.appModel
        delegate: QtObject {
            readonly property string name: model.name
            readonly property int appid: model.appid
        }
    }

    Timer {
        id: wakeTimeout
        interval: 90000
        onTriggered: {
            if (waking) {
                waking = false
                connectAfterWake = false
                showError(qsTr("The PC did not answer after 90 seconds. If it was off rather than asleep, check the wake settings in its BIOS."))
            }
        }
    }

    Connections {
        target: LinkWaker
        function onFailed(message) { wakeNote = message }
    }

    Connections {
        target: FreeboxWaker
        function onFailed(message) {
            // At home the direct signal is enough: the error is only shown if the PC does not come back.
            console.warn("Freebox:", message)
            wakeNote = message
        }
    }

    readonly property bool lively: Window.active && StackView.status === StackView.Active

    Item {
        id: stage
        anchors.top: parent.top
        anchors.bottom: controls.top
        anchors.bottomMargin: 34
        width: parent.width

        readonly property real ratio: pcView.macPixels.height > 0 ? pcView.macPixels.width / pcView.macPixels.height : 1.6
        readonly property real screenHeight: Math.min(height - 14, (pcs.count > 1 ? width * 0.62 : width - 180) / ratio, 620)
        readonly property real screenWidth: screenHeight * ratio
        // Slides when another PC is chosen
        property real position: pcView.selectedPc
        Behavior on position { NumberAnimation { duration: 520; easing.type: Easing.OutCubic } }

        // Nothing yet
        GlassScreen {
            anchors.horizontalCenter: parent.horizontalCenter
            y: 6
            width: stage.screenWidth
            height: stage.screenHeight
            visible: pcs.count === 0
            searching: true
            lively: pcView.lively && visible

            Column {
                anchors.centerIn: parent
                width: Math.min(parent.width - 64, 520)
                spacing: 10

                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    text: qsTr("Let's find your PC")
                    color: Theme.text
                    font.pixelSize: 38
                    font.weight: Font.DemiBold
                    font.letterSpacing: -0.6
                    horizontalAlignment: Text.AlignHCenter
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 20
                }
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    color: Theme.muted
                    font.pixelSize: 15
                    lineHeight: 1.2
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: addPcDialog.pendingAddress ? qsTr("Contacting %1…").arg(addPcDialog.pendingAddress)
                        : StreamingPreferences.enableMdns ? qsTr("It shows up by itself as soon as it is on, on the same network.")
                                                          : qsTr("Enter your PC's address to get started.")
                }
                Item { width: 1; height: 10 }
                PillButton {
                    id: addressButton
                    anchors.horizontalCenter: parent.horizontalCenter
                    primary: true
                    text: qsTr("Enter its address")
                    onClicked: pcView.mainAction()
                }
            }
        }

        Repeater {
            id: screens
            model: pcs.count

            GlassScreen {
                id: screen
                required property int index
                readonly property var pc: pcs.objectAt(index)
                readonly property real offset: index - stage.position
                readonly property bool front: pcView.selectedPc === index
                readonly property bool isWaking: front && pcView.waking

                function focusMain() { mainButton.forceActiveFocus() }

                width: stage.screenWidth
                height: stage.screenHeight
                x: (stage.width - width) / 2 + offset * (width * 0.84)
                y: Math.max(6, (stage.height - height) / 2 - 8)
                z: -Math.abs(offset)
                scale: 1 - 0.2 * Math.min(1, Math.abs(offset))
                opacity: Math.max(0, 1 - 0.45 * Math.min(1, Math.abs(offset)) - 0.6 * Math.max(0, Math.abs(offset) - 1))
                visible: opacity > 0.01 && pc !== null
                lit: pc !== null && pc.online
                waking: isWaking
                searching: pc !== null && pc.unknown && !isWaking
                lively: pcView.lively && front

                Column {
                    anchors.centerIn: parent
                    anchors.verticalCenterOffset: -8
                    width: parent.width - 64
                    spacing: 12

                    // State first: a light and a few words
                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: 9
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 8
                            height: 8
                            radius: 4
                            color: !screen.pc || screen.pc.unknown ? Theme.muted : screen.pc.online ? Theme.lit : Theme.standby
                            Behavior on color { ColorAnimation { duration: 400 } }
                        }
                        Text {
                            textFormat: Text.PlainText
                            width: Math.min(implicitWidth, screen.width - 100)
                            color: Theme.muted
                            font.pixelSize: 15
                            elide: Text.ElideRight
                            text: {
                                if (!screen.pc) return ""
                                if (screen.isWaking) return qsTr("Waking up, this takes a few seconds")
                                if (screen.pc.unknown) return qsTr("Looking for the PC…")
                                if (!screen.pc.online) return screen.pc.wakeable ? qsTr("Asleep or off") : qsTr("Unreachable")
                                if (!screen.pc.paired) return qsTr("Found. This Mac is not allowed yet")
                                return screen.pc.busy ? qsTr("A session is already open") : qsTr("On and ready")
                            }
                        }
                    }

                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        text: screen.pc ? screen.pc.name : ""
                        color: Theme.text
                        font.pixelSize: Math.max(34, Math.min(60, screen.height * 0.135))
                        font.weight: Font.DemiBold
                        font.letterSpacing: -1.2
                        horizontalAlignment: Text.AlignHCenter
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: 22
                        elide: Text.ElideRight
                    }

                    Item { width: 1; height: 8 }

                    PillButton {
                        id: mainButton
                        anchors.horizontalCenter: parent.horizontalCenter
                        focus: screen.front
                        activeFocusOnTab: screen.front
                        primary: true
                        tone: screen.pc && !screen.pc.online ? Theme.standby : Theme.lit
                        glyph: screen.pc && !screen.pc.online && screen.pc.wakeable ? "power" : ""
                        enabled: screen.front && screen.pc !== null && (screen.pc.online || (screen.pc.wakeable && !screen.isWaking))
                        text: {
                            if (!screen.pc) return ""
                            if (!screen.pc.online) return qsTr("Wake and connect")
                            if (!screen.pc.paired) return qsTr("Allow this Mac")
                            return screen.pc.busy ? qsTr("Resume") : qsTr("Connect")
                        }
                        onClicked: pcView.mainAction()

                        opacity: enabled || screen.isWaking || !screen.front ? 1 : 0.45
                        visible: !screen.isWaking
                    }

                    // While it wakes up, a light runs instead of a button that does nothing
                    Item {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 240
                        height: mainButton.height
                        visible: screen.isWaking
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width
                            height: 4
                            radius: 2
                            color: Theme.line
                            clip: true
                            Rectangle {
                                width: 90
                                height: parent.height
                                radius: 2
                                color: Theme.standby
                                NumberAnimation on x {
                                    running: screen.isWaking && pcView.lively
                                    loops: Animation.Infinite
                                    from: -90
                                    to: 240
                                    duration: 1300
                                    easing.type: Easing.InOutQuad
                                }
                            }
                        }
                    }

                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        visible: text !== "" && screen.isWaking
                        text: pcView.wakeNote
                        color: Theme.standby
                        font.pixelSize: 13
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }
                }

                // What the picture will be, in small at the bottom of the glass
                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 20
                    spacing: 18
                    opacity: screen.pc && screen.pc.online && screen.pc.paired ? 1 : 0
                    Behavior on opacity { NumberAnimation { duration: 400 } }
                    Repeater {
                        model: [qsTr("%1 × %2").arg(pcView.macPixels.width).arg(pcView.macPixels.height),
                                qsTr("%1 fps").arg(StreamingPreferences.fps),
                                qsTr("%1 Mbps").arg(Math.round(StreamingPreferences.bitrateKbps / 1000))]
                                .concat(StreamingPreferences.enableYUV444 ? [qsTr("Sharp text")] : [])
                        Text {
                            required property string modelData
                            textFormat: Text.PlainText
                            text: modelData
                            color: Theme.muted
                            font.pixelSize: 13
                            font.features: { "tnum": 1 }
                        }
                    }
                }

                PillButton {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.topMargin: -8
                    anchors.rightMargin: 16
                    visible: screen.front
                    glyph: "more"
                    Accessible.name: qsTr("PC options")
                    onClicked: pcMenu.popup()
                }

                // One of the others: a click brings it to the front
                MouseArea {
                    anchors.fill: parent
                    enabled: !screen.front
                    visible: enabled
                    cursorShape: Qt.PointingHandCursor
                    onClicked: pcView.select(screen.index)
                }
            }
        }

        // Two fingers sideways on the trackpad change PC
        WheelHandler {
            property real travel: 0
            property bool done: false
            enabled: pcs.count > 1
            orientation: Qt.Horizontal
            acceptedDevices: PointerDevice.TouchPad | PointerDevice.Mouse
            onActiveChanged: { travel = 0; done = false }
            onWheel: function(event) {
                travel += event.pixelDelta.x !== 0 ? event.pixelDelta.x : event.angleDelta.x / 2
                if (!done && Math.abs(travel) > 60) {
                    done = true
                    pcView.select(pcView.selectedPc + (travel < 0 ? 1 : -1))
                }
            }
        }
    }

    Keys.onLeftPressed: select(selectedPc - 1)
    Keys.onRightPressed: select(selectedPc + 1)

    // Several PCs: where we are
    Row {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: controls.top
        anchors.bottomMargin: 14
        spacing: 7
        visible: pcs.count > 1
        Repeater {
            model: pcs.count
            Rectangle {
                required property int index
                readonly property bool current: pcView.selectedPc === index
                width: current ? 20 : 6
                height: 6
                radius: 3
                color: current ? Theme.lit : Theme.line
                Behavior on width { NumberAnimation { duration: 320; easing.type: Easing.OutCubic } }
                Behavior on color { ColorAnimation { duration: 320 } }
                TapHandler { margin: 8; onTapped: pcView.select(index) }
            }
        }
    }

    Column {
        id: controls
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 22
        width: Math.min(parent.width - 48, 760)
        // Same height in every state, so that the glass does not jump
        height: 124
        spacing: 12

        SetupSteps {
            width: parent.width
            height: parent.height
            visible: pcView.guided
            current: pcs.count === 0 ? 0 : 2
            steps: [
                { "text": qsTr("Get the PC ready"), "detail": qsTr("Install Sunshine, then Blackglass Companion."), "link": qsTr("Open the guide") },
                { "text": qsTr("Same network"), "detail": qsTr("The PC and this Mac on the same Wi-Fi or cable, this first time.") },
                { "text": qsTr("Allow this Mac"), "detail": qsTr("Four digits to type on the PC, only once.") }
            ]
            onOpened: Qt.openUrlExternally(pcView.guideUrl)
        }

        Row {
            id: pickers
            visible: !pcView.guided
            width: parent.width
            spacing: 12

            ModePicker {
                width: (pickers.width - pickers.spacing) / 2
                options: [
                    { "glyph": "screen", "text": qsTr("Desktop"), "detail": qsTr("Free cursor, sharp text"), "value": true },
                    { "glyph": "gamepad", "text": qsTr("Game"), "detail": qsTr("For 3D games"), "value": false }
                ]
                value: StreamingPreferences.absoluteMouseMode
                onPicked: function(desktop) {
                    // Desktop: free mouse and sharp text. Game: captured mouse and less data.
                    StreamingPreferences.absoluteMouseMode = desktop
                    StreamingPreferences.enableYUV444 = desktop
                    StreamingPreferences.save()
                }
            }

            ModePicker {
                width: (pickers.width - pickers.spacing) / 2
                options: [
                    { "glyph": "home", "text": qsTr("Automatic"), "detail": qsTr("Full at home, lighter away"), "value": "auto" },
                    { "glyph": "away", "text": qsTr("Always light"), "detail": qsTr("For any network"), "value": "light" }
                ]
                value: StreamingPreferences.bitrateKbps === pcView.awayKbps ? "light" : StreamingPreferences.lighterAway ? "auto" : ""
                onPicked: function(quality) {
                    StreamingPreferences.lighterAway = true
                    if (quality === "light" || StreamingPreferences.bitrateKbps === pcView.awayKbps) {
                        StreamingPreferences.autoAdjustBitrate = false
                        StreamingPreferences.bitrateKbps = quality === "light" ? pcView.awayKbps : pcView.homeKbps
                    }
                    StreamingPreferences.save()
                }
            }
        }

        ListView {
            id: shelf
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(contentWidth, parent.width)
            height: 54
            visible: pcView.ready && count > 1
            orientation: ListView.Horizontal
            spacing: 10
            clip: true
            model: pcView.appModel

            delegate: PillButton {
                id: tile
                height: 54
                width: Math.min(tileName.implicitWidth, 170) + 68
                readonly property bool desktop: model.name.toLowerCase() === "desktop"
                readonly property string label: desktop ? qsTr("Desktop") : model.name
                readonly property bool hasCover: String(model.boxart).indexOf("no_app_image") < 0
                Accessible.name: label
                onClicked: pcView.launch({ "name": model.name, "appid": model.appid })

                background: Rectangle {
                    radius: 16
                    color: tile.hovered ? Theme.raised : Theme.glass
                    border.width: tile.visualFocus ? 2 : 1
                    border.color: tile.visualFocus ? Theme.lit : tile.hovered ? Qt.alpha(Theme.lit, 0.35) : Theme.line
                    Behavior on color { ColorAnimation { duration: 140 } }
                }

                contentItem: Item {
                    Rectangle {
                        x: 8
                        anchors.verticalCenter: parent.verticalCenter
                        width: 38
                        height: 38
                        radius: 10
                        color: Theme.litDeep
                        visible: !tile.hasCover || cover.status !== Image.Ready
                        Glyph {
                            anchors.centerIn: parent
                            name: tile.desktop ? "screen" : "gamepad"
                            size: 20
                            color: Theme.lit
                        }
                    }
                    Image {
                        id: cover
                        x: 10
                        anchors.verticalCenter: parent.verticalCenter
                        width: 32
                        height: 42
                        visible: tile.hasCover && status === Image.Ready
                        source: tile.hasCover ? model.boxart : ""
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        mipmap: true
                    }
                    Text {
                        textFormat: Text.PlainText
                        id: tileName
                        x: 56
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(implicitWidth, 170)
                        text: tile.label
                        color: Theme.text
                        font.pixelSize: 14
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }

    Menu {
        id: pcMenu
        MenuItem {
            text: qsTr("All apps")
            enabled: pcView.ready
            onTriggered: stackView.push(Qt.createComponent("AppView.qml"), {
                                            "computerUuid": pcView.pc.uuid,
                                            "objectName": pcView.pc.name,
                                            "showHiddenGames": true
                                        })
        }
        MenuItem {
            text: qsTr("Test the network")
            onTriggered: {
                computerModel.testConnectionForComputer(pcView.pc.row)
                testConnectionDialog.open()
            }
        }
        MenuItem {
            text: qsTr("Rename")
            onTriggered: {
                renamePcDialog.pcUuid = pcView.pc.uuid
                renamePcDialog.originalName = pcView.pc.name
                renamePcDialog.open()
            }
        }
        MenuItem {
            text: qsTr("Technical details")
            onTriggered: {
                detailsDialog.text = pcView.pc.details
                detailsDialog.open()
            }
        }
        MenuItem {
            text: qsTr("Remove this PC")
            onTriggered: {
                deletePcDialog.pcUuid = pcView.pc.uuid
                deletePcDialog.pcName = pcView.pc.name
                deletePcDialog.open()
            }
        }
    }

    ErrorMessageDialog {
        id: errorDialog
        helpUrl: "https://github.com/moonlight-stream/moonlight-docs/wiki/Setup-Guide"
    }

    NavigableDialog {
        id: pairDialog
        closePolicy: Popup.CloseOnEscape

        property string pin: "0000"
        property bool pairingInProgress: false

        standardButtons: Dialog.Cancel
        onAboutToShow: pairingInProgress = true
        onAboutToHide: pairingInProgress = false

        ColumnLayout {
            spacing: 18

            Text {
                textFormat: Text.PlainText
                Layout.preferredWidth: 380
                text: qsTr("On the PC, Blackglass Companion opens and asks for this code. Without it, use the PIN page of Sunshine (localhost:47990).")
                color: Theme.text
                font.pixelSize: 15
                wrapMode: Text.Wrap
            }

            Row {
                Layout.alignment: Qt.AlignHCenter
                spacing: 10
                Repeater {
                    model: pairDialog.pin.split("")
                    Rectangle {
                        required property string modelData
                        width: 54
                        height: 66
                        radius: 10
                        color: Theme.ink
                        border.color: Theme.line
                        Text {
                            textFormat: Text.PlainText
                            anchors.centerIn: parent
                            text: parent.modelData
                            color: Theme.lit
                            font.pixelSize: 34
                            font.weight: Font.DemiBold
                        }
                    }
                }
            }

            Text {
                textFormat: Text.PlainText
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("This window will close by itself.")
                color: Theme.muted
                font.pixelSize: 13
            }
        }
    }

    NavigableMessageDialog {
        id: quitAppDialog
        property string appName: ""
        property var nextApp: null
        text: qsTr("Quit %1? Anything not saved will be lost.").arg(appName)
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: {
            pcView.refreshMacPixels()
            stackView.push(Qt.createComponent("QuitSegue.qml"), {
                               "appName": appName,
                               "quitRunningAppFn": function() { appModel.quitRunningApp() },
                               "nextAppName": nextApp.name,
                               "nextSession": appModel.createSessionForApp(nextApp.appid)
                           })
        }
    }

    NavigableMessageDialog {
        id: deletePcDialog
        property string pcUuid: ""
        property string pcName: ""
        text: qsTr("Remove %1 from this Mac? You will have to allow it again to connect.").arg(pcName)
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: computerModel.deleteComputer(pcUuid)
    }

    NavigableMessageDialog {
        id: testConnectionDialog
        closePolicy: Popup.CloseOnEscape
        standardButtons: Dialog.Ok

        onAboutToShow: {
            text = qsTr("Testing the network…")
            showSpinner = true
        }

        function connectionTestComplete(result, blockedPorts) {
            if (result === -1) {
                text = qsTr("The test could not run: the test servers are unreachable. Check your Internet connection.")
            } else if (result === 0) {
                text = qsTr("This network does not block the connection to the PC.")
            } else {
                text = qsTr("This network blocks ports that are needed. Use a VPN to your home, such as WireGuard.") + "\n\n" + blockedPorts
            }
            showSpinner = false
        }
    }

    NavigableMessageDialog {
        id: detailsDialog
        standardButtons: Dialog.Ok
    }

    NavigableDialog {
        id: renamePcDialog
        property string originalName
        property string pcUuid: ""

        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: renameField.forceActiveFocus()
        onClosed: renameField.clear()
        onAccepted: {
            if (renameField.text) {
                computerModel.renameComputer(pcUuid, renameField.text)
            }
        }

        ColumnLayout {
            Label { text: qsTr("New name for the PC") }
            TextField {
                id: renameField
                Layout.preferredWidth: 300
                placeholderText: renamePcDialog.originalName
                focus: true
                Keys.onReturnPressed: renamePcDialog.accept()
                Keys.onEnterPressed: renamePcDialog.accept()
            }
        }
    }
}
