import QtQuick
import QtQuick.Controls.Basic
import Fragman.UI

// A panel in the middle of the window with everything behind it dimmed.
Popup {
    parent: Overlay.overlay
    anchors.centerIn: parent
    padding: 24
    modal: true
    focus: true

    Overlay.modal: Rectangle {
        color: Qt.rgba(0, 0, 0, 0.6)
    }

    background: Rectangle {
        radius: 6
        color: Theme.surfaceCard
        border.width: 1
        border.color: Theme.hairlineStrong
    }
}
