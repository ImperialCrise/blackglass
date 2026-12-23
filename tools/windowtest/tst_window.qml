import QtQuick
import QtQuick.Controls
import QtTest

import MacDesk 1.0
import StreamingPreferences 1.0
import SystemProperties 1.0

// The main window: closed into the menu bar, back from it, opened at login, and Touch ID before the PC
TestCase {
    id: test
    name: "Window"

    // What main.cpp gives to main.qml
    property bool isGuiLaunch: true
    property var initialView: page

    property var window: null
    property int connections: 0
    property var page: Component {
        Item {
            property var pc: ({ name: "Gaming PC", online: true, paired: true, unknown: false, wakeable: true })
            property bool waking: false
            property bool front: StackView.status === StackView.Active
            function mainAction() { if (front) test.connections++ }
            function wake() {}
        }
    }

    function open() {
        SystemProperties.isDarwin = true
        var component = Qt.createComponent("../../app/gui/main.qml")
        compare(component.status, Component.Ready, component.errorString())
        window = component.createObject(null)
        verify(window)
    }

    function cleanup() {
        if (window) {
            window.destroy()
            window = null
        }
        connections = 0
        StreamingPreferences.menuBarIcon = false
        StreamingPreferences.touchId = false
        MacDesk.openedByLogin = false
        MacDesk.quitting = false
        wait(10)
    }

    function test_closedForReal() {
        open()
        verify(window.visible)
        window.close()
        verify(!window.visible)
        verify(!window.putAway)
    }

    function test_closedIntoTheMenuBar() {
        StreamingPreferences.menuBarIcon = true
        open()
        window.close()
        verify(!window.visible)
        verify(window.putAway)
        window.comeBack()
        verify(window.visible)
        verify(!window.putAway)
        MacDesk.quitting = true
        window.close()
        verify(!window.putAway)
    }

    function test_openedAtLogin() {
        StreamingPreferences.menuBarIcon = true
        MacDesk.openedByLogin = true
        open()
        verify(!window.visible)
        window.comeBack()
        verify(window.visible)
    }

    function test_connectFromTheMenuBar() {
        StreamingPreferences.menuBarIcon = true
        open()
        var bar = window.menuBarItem
        verify(bar)
        compare(bar.pc.name, "Gaming PC")
        verify(bar.awake)
        window.close()
        bar.opened()
        verify(window.pollingActive)
        bar.homeWanted()
        bar.home.mainAction()
        verify(window.visible)
        compare(connections, 1)
    }

    function test_touchId() {
        open()
        var opened = 0
        window.unlock("open the PC", function() { opened++ })
        compare(opened, 1, "not asked for: opens at once")

        StreamingPreferences.touchId = true
        window.unlock("open the PC", function() { opened++ })
        compare(opened, 2, "the right finger")

        // Refused
        window.afterUnlock = function() { opened++ }
        MacDesk.authenticated(false)
        compare(opened, 2)
        MacDesk.authenticated(true)
        compare(opened, 2, "an old question opens nothing")
    }
}
