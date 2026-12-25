import QtQuick

// Lets an item be dragged out of the window as a file.
DragHandler {
    id: drag

    signal started()

    target: null
    acceptedButtons: Qt.LeftButton
    acceptedDevices: PointerDevice.Mouse
    dragThreshold: 10
    grabPermissions: PointerHandler.CanTakeOverFromAnything
    onActiveChanged: if (drag.active) drag.started()
}
