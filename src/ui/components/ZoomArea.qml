import QtQuick

MouseArea {
    id: area

    // Anything with zoomLevel, zoomAt() and panBy(): the video player or the screenshot view.
    property var target: null
    property bool zoomEnabled: true
    property bool clickable: true
    readonly property bool zoomed: area.target !== null && area.target.zoomLevel > 1.01

    property real lastX: 0
    property real lastY: 0
    property real pressX: 0
    property real pressY: 0
    property bool movedBeyondClick: false

    signal tapped()

    hoverEnabled: true
    cursorShape: area.zoomed
        ? (area.pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor)
        : (area.clickable ? Qt.PointingHandCursor : Qt.ArrowCursor)

    onWheel: function(wheel) {
        const notches = wheel.angleDelta.y / 120
        if (!area.zoomEnabled || !area.target || Math.abs(notches) < 0.01)
            return
        area.target.zoomAt(Math.pow(1.18, notches), wheel.x / Math.max(1, width), wheel.y / Math.max(1, height))
    }
    onPressed: function(mouse) {
        area.lastX = area.pressX = mouse.x
        area.lastY = area.pressY = mouse.y
        area.movedBeyondClick = false
    }
    onPositionChanged: function(mouse) {
        if (!area.pressed)
            return
        if (Math.hypot(mouse.x - area.pressX, mouse.y - area.pressY) > 6)
            area.movedBeyondClick = true
        if (!area.zoomed)
            return
        const zoom = area.target.zoomLevel
        area.target.panBy((mouse.x - area.lastX) / Math.max(1, width) / zoom,
                          (mouse.y - area.lastY) / Math.max(1, height) / zoom)
        area.lastX = mouse.x
        area.lastY = mouse.y
    }
    onClicked: if (!area.movedBeyondClick) area.tapped()
}
