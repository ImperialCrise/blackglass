import QtQuick
import QtQuick.Controls

Dialog {
    id: baseDialog
    modal: true
    anchors.centerIn: Overlay.overlay
    padding: 24

    background: Rectangle {
        color: Theme.panel
        radius: 16
        border.color: Theme.line
    }

    footer: DialogButtonBox {
        standardButtons: baseDialog.standardButtons
        visible: count > 0
        background: null
    }

    Overlay.modal: Rectangle {
        color: "#99060a0c"
    }

    onClosed: {
        // We must force focus back to the last item. If we don't,
        // gamepad and keyboard navigation will break after a
        // dialog appears.
        stackView.forceActiveFocus()
    }
}
