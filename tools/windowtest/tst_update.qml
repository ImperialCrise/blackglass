import QtQuick
import QtQuick.Controls
import QtTest

import Updater 1.0

// The card of a new version: nothing without a click, and never during a session
TestCase {
    id: test
    name: "Update"
    when: windowShown
    width: 900
    height: 700
    visible: true

    property var card: null

    function init() {
        Updater.state = Updater.Available
        Updater.problem = Updater.None
        Updater.calls = []
        var component = Qt.createComponent("../../app/gui/UpdateCard.qml")
        compare(component.status, Component.Ready, component.errorString())
        card = component.createObject(test)
    }

    function cleanup() { card.destroy(); wait(10) }

    function become(state, problem) {
        Updater.state = state
        Updater.problem = problem || Updater.None
        Updater.changed()
    }

    function press() {
        tryCompare(card, "opened", true)
        keyClick(Qt.Key_Return)
    }

    function test_oneClick() {
        card.open()
        tryCompare(card, "opened", true)
        compare(Updater.calls.length, 0, "nothing by itself")
        press()
        compare(Updater.calls.join(), "download")
        become(Updater.Unpacking)
        become(Updater.Ready)
        compare(Updater.calls.join(), "download,install")
    }

    function test_closedMeanwhile() {
        card.open()
        press()
        card.close()
        tryCompare(card, "visible", false)
        become(Updater.Ready)
        compare(Updater.calls.join(), "download", "waits for a click")
        card.open()
        tryCompare(card, "opened", true)
        compare(Updater.calls.join(), "download,install")
    }

    function test_neverDuringASession() {
        card.open()
        press()
        card.streaming = true
        become(Updater.Ready)
        compare(Updater.calls.join(), "download")
        tryCompare(card, "visible", false)
    }

    function test_macOSRefuses() {
        card.open()
        tryCompare(card, "opened", true)
        become(Updater.Ready, Updater.NotAllowed)
        compare(Updater.calls.length, 0, "no loop")
        press()
        compare(Updater.calls.join(), "permission")
    }
}
