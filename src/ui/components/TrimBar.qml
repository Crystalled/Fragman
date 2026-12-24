pragma ComponentBehavior: Bound

import QtQuick
import ClipStudio.UI

Item {
    id: bar

    property double durationMs: 0
    property double positionMs: 0
    property double startMs: 0
    property double endMs: 0
    property bool hasRange: false
    property bool detailed: false
    property var bookmarks: []
    readonly property bool dragging: area.pressed

    signal seekRequested(double ms, bool settled)
    signal rangeRequested(double startMs, double endMs)
    signal rangeCleared()

    readonly property real startX: bar.durationMs > 0 ? bar.startMs / bar.durationMs * bar.width : 0
    readonly property real endX: bar.durationMs > 0 ? bar.endMs / bar.durationMs * bar.width : bar.width
    readonly property real filmHeight: bar.detailed ? Math.round(bar.height * 0.64) : 0
    readonly property int gripWidth: bar.detailed ? 13 : 4

    implicitHeight: bar.detailed ? 84 : 50

    function msAt(xPos) {
        return Math.max(0, Math.min(1, xPos / Math.max(1, bar.width))) * bar.durationMs
    }

    function timeText(ms) {
        const total = Math.floor(Math.max(0, ms) / 100) / 10
        const minutes = Math.floor(total / 60)
        const seconds = (total - minutes * 60).toFixed(1)
        return minutes + ":" + (seconds < 10 ? "0" : "") + seconds
    }

    Rectangle {
        visible: bar.detailed
        anchors.fill: parent
        radius: 4
        color: Theme.surfaceCard
    }

    Row {
        id: film

        readonly property int cells: Math.max(1, Math.min(14, Math.round(width / Math.max(1, bar.filmHeight * 16 / 9))))

        visible: bar.detailed && String(clipMedia.filmstrip).length > 0
        width: parent.width
        height: bar.filmHeight

        Repeater {
            model: film.visible ? film.cells : 0

            Image {
                required property int index
                width: film.width / film.cells
                height: film.height
                source: clipMedia.filmstrip
                sourceClipRect: Qt.rect(Math.floor((index + 0.5) * 14 / film.cells) * 160, 0, 160, 90)
                fillMode: Image.PreserveAspectCrop
                clip: true
                asynchronous: true
            }
        }
    }

    Rectangle {
        visible: bar.hasRange && !bar.detailed
        x: bar.startX
        width: Math.max(0, bar.endX - bar.startX)
        height: parent.height
        radius: 3
        color: Qt.rgba(1.0, 0.847, 0.290, 0.13)
    }

    Rectangle {
        visible: clipMedia.waveform.length === 0
        y: Math.round(wave.y + wave.height / 2)
        width: parent.width
        height: 2
        color: Qt.rgba(1, 1, 1, 0.3)
    }

    WaveformItem {
        id: wave
        x: 0
        y: bar.detailed ? bar.filmHeight + 4 : 8
        width: parent.width
        height: parent.height - y - (bar.detailed ? 4 : 8)
        levels: clipMedia.waveform
        color: Qt.rgba(1, 1, 1, 0.4)
        rangeColor: Theme.primary
        rangeStart: bar.hasRange ? bar.startX / bar.width : 2
        rangeEnd: bar.hasRange ? bar.endX / bar.width : 2
    }

    Rectangle {
        visible: bar.detailed && bar.hasRange
        width: Math.max(0, bar.startX)
        height: parent.height
        color: Qt.rgba(0.027, 0.027, 0.031, 0.72)
    }

    Rectangle {
        visible: bar.detailed && bar.hasRange
        x: bar.endX
        width: Math.max(0, bar.width - bar.endX)
        height: parent.height
        color: Qt.rgba(0.027, 0.027, 0.031, 0.72)
    }

    Rectangle {
        visible: bar.detailed && bar.hasRange
        x: bar.startX
        width: Math.max(0, bar.endX - bar.startX)
        height: parent.height
        radius: 4
        color: "transparent"
        border.width: 2
        border.color: Theme.primary
    }

    Repeater {
        model: 2

        Rectangle {
            id: grip
            required property int index
            x: grip.index === 0 ? bar.startX : bar.endX - width
            width: bar.gripWidth
            height: bar.height
            radius: bar.detailed ? 4 : 2
            color: Theme.primary

            Rectangle {
                visible: bar.detailed
                anchors.centerIn: parent
                width: 2
                height: 22
                radius: 1
                color: Theme.textOnPrimary
            }
        }
    }

    Repeater {
        model: bar.durationMs > 0 ? bar.bookmarks : []

        Item {
            id: mark
            required property var modelData
            x: Math.round(mark.modelData.timestampMs / bar.durationMs * bar.width)
            height: bar.height

            Rectangle {
                x: -1
                width: 2
                height: parent.height
                color: Theme.statusWarning
            }
            Rectangle {
                x: -5
                y: -5
                width: 10
                height: 10
                radius: 2
                rotation: 45
                color: Theme.statusWarning
            }
        }
    }

    Rectangle {
        visible: bar.durationMs > 0
        x: Math.round(Math.max(0, Math.min(1, bar.positionMs / Math.max(1, bar.durationMs))) * (bar.width - width))
        y: -5
        width: bar.detailed ? 3 : 2
        height: parent.height + 10
        color: Theme.ink
    }

    Rectangle {
        visible: area.containsMouse || area.pressed
        x: Math.max(0, Math.min(bar.width - width, area.mouseX - width / 2))
        y: -height - 8
        width: timeLabel.implicitWidth + 14
        height: 24
        radius: 3
        color: Theme.surfaceRaised

        Text {
            id: timeLabel
            anchors.centerIn: parent
            text: area.pressed && area.part === "slide"
                ? bar.timeText(bar.startMs) + " – " + bar.timeText(bar.endMs)
                : bar.timeText(area.targetMs(area.mouseX))
            font.family: Theme.fontSans
            font.pixelSize: 13
            font.weight: Font.DemiBold
            color: Theme.ink
        }
    }

    MouseArea {
        id: area

        property string part: ""
        property real grabOffset: 0
        property bool moved: false
        property real slideFromMs: 0
        property real slideLength: 0

        function partAt(xPos) {
            const reach = Math.max(12, bar.gripWidth + 4)
            const toStart = Math.abs(xPos - bar.startX)
            const toEnd = Math.abs(xPos - bar.endX)
            if (Math.min(toStart, toEnd) > reach)
                return "seek"
            return toStart < toEnd || (toStart === toEnd && xPos < bar.startX) ? "start" : "end"
        }

        // Positions close to a bookmark land exactly on it.
        function targetMs(xPos) {
            const ms = bar.msAt(xPos - (area.pressed ? area.grabOffset : 0))
            const reach = 6 / Math.max(1, bar.width) * bar.durationMs
            for (let i = 0; i < bar.bookmarks.length; ++i) {
                if (Math.abs(bar.bookmarks[i].timestampMs - ms) <= reach)
                    return bar.bookmarks[i].timestampMs
            }
            return ms
        }

        function apply(xPos, settled) {
            if (area.part === "slide") {
                const start = Math.max(0, Math.min(bar.durationMs - area.slideLength, bar.msAt(xPos) - area.slideFromMs))
                bar.rangeRequested(start, start + area.slideLength)
                bar.seekRequested(start, settled)
                return
            }
            const ms = area.targetMs(xPos)
            if (area.part === "start")
                bar.rangeRequested(Math.min(ms, bar.endMs - 300), bar.endMs)
            else if (area.part === "end")
                bar.rangeRequested(bar.startMs, Math.max(ms, bar.startMs + 300))
            bar.seekRequested(ms, settled)
        }

        anchors.fill: parent
        anchors.topMargin: -4
        anchors.bottomMargin: -4
        hoverEnabled: true
        preventStealing: true
        cursorShape: (pressed ? area.part : area.partAt(mouseX)) === "seek"
            ? Qt.PointingHandCursor
            : (pressed && area.part === "slide" ? Qt.ClosedHandCursor : Qt.SizeHorCursor)
        onPressed: function(mouse) {
            area.moved = false
            area.grabOffset = 0
            area.part = area.partAt(mouse.x)
            const pressMs = bar.msAt(mouse.x)
            if ((mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) && bar.hasRange
                && pressMs >= bar.startMs && pressMs <= bar.endMs) {
                area.part = "slide"
                area.slideFromMs = pressMs - bar.startMs
                area.slideLength = bar.endMs - bar.startMs
            } else if (area.part === "seek") {
                area.apply(mouse.x, false)
            } else {
                area.grabOffset = mouse.x - (area.part === "start" ? bar.startX : bar.endX)
            }
        }
        onPositionChanged: function(mouse) {
            if (!area.pressed)
                return
            area.moved = true
            area.apply(mouse.x, false)
        }
        onReleased: function(mouse) {
            if (area.moved || area.part === "seek")
                area.apply(mouse.x, true)
        }
        onDoubleClicked: bar.rangeCleared()
    }
}
