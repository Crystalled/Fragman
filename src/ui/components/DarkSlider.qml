pragma ComponentBehavior: Bound

import QtQuick
import ClipStudio.UI

Item {
    id: control

    property real from: 0.0
    property real to: 1.0
    property real value: 0.0
    property real stepSize: 0.0

    property color fillColor: Theme.primary
    property color trackColor: Theme.hairlineStrong
    property int trackHeight: 4
    property int handleDiameter: 14
    property real notchPosition: -1.0

    property bool _dragging: false
    readonly property bool pressed: control._dragging || dragArea.pressed
    readonly property bool hovered: dragArea.containsMouse
    readonly property real visualPosition: {
        var span = control.to - control.from
        if (Math.abs(span) < 0.000001)
            return 0.0
        return Math.max(0.0, Math.min(1.0, (control.value - control.from) / span))
    }

    signal moved()

    function _valueForX(mouseX) {
        var halfHandle = control.handleDiameter * 0.5
        var usable = Math.max(1.0, control.width - control.handleDiameter)
        var t = Math.max(0.0, Math.min(1.0, (mouseX - halfHandle) / usable))
        var raw = control.from + t * (control.to - control.from)
        if (control.stepSize > 0.0) {
            raw = control.from + Math.round((raw - control.from) / control.stepSize) * control.stepSize
        }
        var lo = Math.min(control.from, control.to)
        var hi = Math.max(control.from, control.to)
        return Math.max(lo, Math.min(hi, raw))
    }

    readonly property bool visualFocus: control.activeFocus
    readonly property real radius: 6

    function _nudge(direction) {
        var step = control.stepSize > 0.0 ? control.stepSize : (control.to - control.from) / 100.0
        var next = Math.max(control.from, Math.min(control.to, control.value + direction * step))
        if (Math.abs(next - control.value) > 0.0001) {
            control._dragging = true
            control.value = next
            control.moved()
            control._dragging = false
        }
    }

    activeFocusOnTab: control.enabled
    Keys.onLeftPressed: control._nudge(-1)
    Keys.onRightPressed: control._nudge(1)

    implicitWidth: 160
    implicitHeight: Math.max(24, control.handleDiameter + 10)

    Item {
        id: trackArea

        x: 0
        y: (control.height - height) * 0.5
        width: control.width
        height: Math.max(control.trackHeight, 12)

        readonly property real usableSpan: Math.max(0, width - control.handleDiameter)
        readonly property real knobCenterX: (control.handleDiameter * 0.5) + (control.visualPosition * usableSpan)

        Rectangle {
            id: railRect

            anchors.verticalCenter: parent.verticalCenter
            width: parent.width
            height: control.trackHeight
            radius: control.trackHeight * 0.5
            color: control.trackColor

            Rectangle {
                width: {
                    if (control.visualPosition <= 0.0001)
                        return 0
                    if (control.visualPosition >= 0.9999)
                        return railRect.width
                    return Math.max(0, Math.min(railRect.width, trackArea.knobCenterX))
                }
                height: railRect.height
                radius: railRect.radius
                color: control.enabled ? control.fillColor : Theme.faint
            }
        }

        Rectangle {
            visible: control.notchPosition >= 0.0 && control.notchPosition <= 1.0
            x: Math.round((control.handleDiameter * 0.5) + (control.notchPosition * trackArea.usableSpan)) - 1
            anchors.verticalCenter: parent.verticalCenter
            width: 2
            height: 10
            radius: 1
            color: Theme.mute
            opacity: control.enabled ? 0.72 : 0.35
        }
    }

    Rectangle {
        id: knob

        x: control.visualPosition * Math.max(0, control.width - width)
        y: (control.height - height) * 0.5
        width: control.handleDiameter
        height: control.handleDiameter
        radius: width * 0.5
        color: control.enabled ? Theme.ink : Theme.faint
        border.width: 2
        border.color: control.pressed ? control.fillColor : Theme.surfaceCard
        scale: control.pressed ? 1.12 : (control.hovered && control.enabled ? 1.06 : 1.0)

        Behavior on scale {
            NumberAnimation { duration: 100; easing.type: Easing.OutCubic }
        }
    }

    MouseArea {
        id: dragArea

        anchors.fill: parent
        enabled: control.enabled
        hoverEnabled: true
        preventStealing: true
        acceptedButtons: Qt.LeftButton
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor

        onPressed: function(mouse) {
            mouse.accepted = true
            control._dragging = true
            var nextVal = control._valueForX(mouse.x)
            if (Math.abs(nextVal - control.value) > 0.0001) {
                control.value = nextVal
            }
            control.moved()
        }

        onPositionChanged: function(mouse) {
            if (!control._dragging && !pressed)
                return
            var nextVal = control._valueForX(mouse.x)
            if (Math.abs(nextVal - control.value) > 0.0001) {
                control.value = nextVal
                control.moved()
            }
        }

        onReleased: function(mouse) {
            var nextVal = control._valueForX(mouse.x)
            if (Math.abs(nextVal - control.value) > 0.0001) {
                control.value = nextVal
            }
            control._dragging = false
        }

        onCanceled: {
            control._dragging = false
        }
    }
}
