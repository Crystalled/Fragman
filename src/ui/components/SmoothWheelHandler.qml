pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic

WheelHandler {
    id: handler

    required property Flickable flickable
    property real pixelsPerNotch: 150
    property int smoothDuration: 115
    property real targetY: 0

    function minY() {
        return handler.flickable ? (handler.flickable.originY - handler.flickable.topMargin) : 0
    }

    function maxY() {
        var lo = 0
        if (!handler.flickable)
            return 0
        lo = handler.minY()
        return Math.max(
            lo,
            handler.flickable.originY + handler.flickable.contentHeight + handler.flickable.bottomMargin - handler.flickable.height)
    }

    function clampY(y) {
        return Math.max(handler.minY(), Math.min(handler.maxY(), y))
    }

    function stopAnimation() {
        if (handler._scrollAnim.running)
            handler._scrollAnim.stop()
        if (handler.flickable)
            handler.targetY = handler.clampY(handler.flickable.contentY)
    }

    property NumberAnimation _scrollAnim: NumberAnimation {
        target: handler.flickable
        property: "contentY"
        duration: handler.smoothDuration
        easing.type: Easing.OutCubic
    }

    property Connections _flickConn: Connections {
        target: handler.flickable

        function onDraggingChanged() {
            if (handler.flickable && handler.flickable.dragging)
                handler.stopAnimation()
        }

        function onFlickingChanged() {
            if (handler.flickable && handler.flickable.flicking)
                handler.stopAnimation()
        }

        function onContentHeightChanged() {
            var hi = 0
            if (!handler.flickable)
                return
            hi = handler.maxY()
            if (handler._scrollAnim.running) {
                handler.targetY = handler.clampY(handler.targetY)
                if (handler.flickable.contentY > hi) {
                    handler._scrollAnim.stop()
                    handler.flickable.contentY = hi
                }
            } else if (handler.flickable.contentY > hi) {
                handler.flickable.contentY = hi
                handler.targetY = hi
            }
        }

        function onHeightChanged() {
            if (!handler.flickable)
                return
            handler.targetY = handler.clampY(handler.targetY)
            if (!handler._scrollAnim.running) {
                let clamped = handler.clampY(handler.flickable.contentY)
                if (Math.abs(clamped - handler.flickable.contentY) > 0.5)
                    handler.flickable.contentY = clamped
            }
        }
    }

    property Connections _barConn: Connections {
        target: handler.flickable ? handler.flickable.ScrollBar.vertical : null

        function onPressedChanged() {
            if (handler.flickable && handler.flickable.ScrollBar.vertical && handler.flickable.ScrollBar.vertical.pressed)
                handler.stopAnimation()
        }
    }

    target: null
    orientation: Qt.Vertical
    blocking: true
    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    acceptedModifiers: Qt.NoModifier

    onWheel: function(event) {
        var lo = 0
        var hi = 0
        var deltaPx = 0
        var baseY = 0
        var nextY = 0
        var notches = 0

        if (!handler.flickable) {
            event.accepted = false
            return
        }

        lo = handler.minY()
        hi = handler.maxY()
        if (hi <= lo + 0.5) {
            event.accepted = false
            return
        }

        handler.flickable.cancelFlick()

        if (event.pixelDelta && Math.abs(event.pixelDelta.y) > 0) {
            if (handler._scrollAnim.running)
                handler._scrollAnim.stop()
            nextY = Math.max(lo, Math.min(hi, handler.flickable.contentY - (event.pixelDelta.y * 1.4)))
            handler.flickable.contentY = nextY
            handler.targetY = nextY
            event.accepted = true
            return
        }

        if (event.angleDelta.y === 0) {
            event.accepted = false
            return
        }

        notches = event.angleDelta.y / 120.0
        deltaPx = -notches * handler.pixelsPerNotch

        if (handler._scrollAnim.running && ((handler.targetY - handler.flickable.contentY) * deltaPx) >= 0) {
            baseY = handler.targetY
        } else {
            baseY = handler.flickable.contentY
        }

        nextY = Math.max(lo, Math.min(hi, baseY + deltaPx))
        handler.targetY = nextY
        event.accepted = true

        if (Math.abs(nextY - handler.flickable.contentY) < 0.25) {
            if (handler._scrollAnim.running)
                handler._scrollAnim.stop()
            handler.flickable.contentY = nextY
            return
        }

        handler._scrollAnim.stop()
        handler._scrollAnim.from = handler.flickable.contentY
        handler._scrollAnim.to = nextY
        handler._scrollAnim.start()
    }
}
