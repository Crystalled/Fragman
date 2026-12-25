import QtQuick

// Tells a click from a double click. The system allows half a second between two clicks, which turns
// quick pause and play clicks into full screen; this one wants them close together in time and place.
Timer {
    id: counter

    property real lastX: 0
    property real lastY: 0

    signal single()
    signal twice()

    function click(x, y) {
        if (counter.running && Math.hypot(x - counter.lastX, y - counter.lastY) < 12) {
            counter.stop()
            counter.twice()
            return
        }
        if (counter.running)
            counter.single()
        counter.lastX = x
        counter.lastY = y
        counter.restart()
    }

    interval: 230
    onTriggered: counter.single()
}
