pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ClipStudio.UI

Rectangle {
    id: timeline

    property double positionSec: 0
    property double durationSec: 0
    property bool playing: false
    property var bookmarks: []
    property double trimStartSec: 0
    property double trimEndSec: 0
    property bool hasTrimRange: false
    property double volume: 100
    property bool muted: false
    property double playbackSpeed: 1.0
    property bool scrubHovered: false
    property real scrubHoverX: 0
    property bool scrubbing: false
    property double scrubSec: 0
    property bool slipDragging: false
    property real slipOriginMouseX: 0
    property double slipOriginStartSec: 0
    property double slipOriginSpanSec: 0
    readonly property double effectivePositionSec: scrubbing ? scrubSec : positionSec

    function beginRangeSlip(mouseXInTrack) {
        var span = editorTrackContainer.effectiveTrimEndSec - timeline.trimStartSec
        if (timeline.durationSec <= 0 || trackBar.width <= 0)
            return false
        if (span < 0.2 || span >= timeline.durationSec - 0.05)
            return false
        timeline.slipOriginMouseX = mouseXInTrack
        timeline.slipOriginStartSec = timeline.trimStartSec
        timeline.slipOriginSpanSec = span
        timeline.slipDragging = true
        timeline.scrubbing = false
        scrubSeekTimer.stop()
        return true
    }

    function updateRangeSlip(mouseXInTrack) {
        var deltaSec = 0
        var maxStart = 0
        var nextStart = 0
        if (!timeline.slipDragging || timeline.durationSec <= 0 || trackBar.width <= 0)
            return
        deltaSec = ((mouseXInTrack - timeline.slipOriginMouseX) / trackBar.width) * timeline.durationSec
        maxStart = Math.max(0, timeline.durationSec - timeline.slipOriginSpanSec)
        nextStart = Math.max(0, Math.min(maxStart, timeline.slipOriginStartSec + deltaSec))
        timeline.setTrimRangeRequested(nextStart, nextStart + timeline.slipOriginSpanSec)
    }

    function endRangeSlip() {
        timeline.slipDragging = false
    }

    function updateScrub(xPos, itemWidth, commitImmediate) {
        if (timeline.durationSec <= 0 || itemWidth <= 0)
            return
        var ratio = Math.max(0, Math.min(1, xPos / itemWidth))
        timeline.scrubSec = ratio * timeline.durationSec
        timeline.scrubHoverX = Math.max(0, Math.min(editorTrackContainer.width, xPos))
        if (commitImmediate) {
            scrubSeekTimer.stop()
            timeline.seekRequested(timeline.scrubSec)
        } else if (!scrubSeekTimer.running) {
            scrubSeekTimer.start()
        }
    }

    Timer {
        id: scrubSeekTimer
        interval: 33
        repeat: false
        onTriggered: timeline.seekRequested(timeline.scrubSec)
    }

    signal scrubStarted()
    signal scrubEnded()
    signal togglePlayPauseRequested()
    signal seekRequested(double seconds)
    signal stepBackwardRequested()
    signal stepForwardRequested()
    signal addBookmarkRequested(double seconds)
    signal prevBookmarkRequested(double seconds)
    signal nextBookmarkRequested(double seconds)
    signal setTrimStartRequested(double seconds)
    signal setTrimEndRequested(double seconds)
    signal setTrimRangeRequested(double startSec, double endSec)
    signal resetTrimRequested()
    signal volumeChangedRequested(double volume)
    signal toggleMuteRequested()
    signal cycleSpeedRequested()

    implicitHeight: timelineCol.implicitHeight + 20
    color: Theme.surface

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: Theme.borderWidth
        color: Theme.hairline
    }

    component PrimaryTransportBtn: Button {
        id: ptrBtn

        property bool isPause: false
        property string tipText: ""

        implicitHeight: 32
        leftPadding: 14
        rightPadding: 14

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }

        DarkToolTip {
            targetHovered: ptrBtn.hovered && ptrBtn.tipText.length > 0
            preferAbove: true
            text: ptrBtn.tipText
        }

        contentItem: RowLayout {
            spacing: 7

            Item {
                Layout.preferredWidth: 10
                Layout.preferredHeight: 11
                Layout.alignment: Qt.AlignVCenter

                Row {
                    anchors.centerIn: parent
                    spacing: 2.5
                    visible: ptrBtn.isPause

                    Rectangle {
                        width: 3
                        height: 10
                        radius: 1
                        color: Theme.textOnPrimary
                    }

                    Rectangle {
                        width: 3
                        height: 10
                        radius: 1
                        color: Theme.textOnPrimary
                    }
                }

                Canvas {
                    anchors.fill: parent
                    visible: !ptrBtn.isPause
                    onVisibleChanged: if (visible) requestPaint()
                    onPaint: {
                        var ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        ctx.fillStyle = String(Theme.textOnPrimary)
                        ctx.beginPath()
                        ctx.moveTo(1.5, 0.5)
                        ctx.lineTo(9.5, 5.5)
                        ctx.lineTo(1.5, 10.5)
                        ctx.closePath()
                        ctx.fill()
                    }
                }
            }

            Text {
                text: ptrBtn.text
                font.family: Theme.fontSans
                font.pixelSize: 12
                font.weight: Font.Bold
                color: Theme.textOnPrimary
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                Layout.alignment: Qt.AlignVCenter
            }
        }

        background: Rectangle {
            radius: Theme.pillRadius
            color: ptrBtn.down ? Theme.primaryPressed : (ptrBtn.hovered ? Theme.primaryHover : Theme.primary)

            Behavior on color {
                ColorAnimation { duration: Theme.animFast }
            }
        }
    }

    component TransportBtn: Button {
        id: trBtn

        property bool active: false
        property string tipText: ""

        implicitHeight: 28
        leftPadding: 9
        rightPadding: 9

        HoverHandler {
            cursorShape: trBtn.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        DarkToolTip {
            targetHovered: trBtn.hovered && trBtn.tipText.length > 0
            preferAbove: true
            text: trBtn.tipText
        }

        contentItem: Text {
            text: trBtn.text
            font.family: Theme.fontSans
            font.pixelSize: 11
            font.weight: Font.Bold
            color: !trBtn.enabled
                ? Theme.faint
                : (trBtn.active ? Theme.textOnPrimary : Theme.ink)
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            radius: Theme.pillRadius
            color: trBtn.active
                ? Theme.ink
                : (trBtn.down
                    ? Theme.surfacePressed
                    : (trBtn.hovered ? Theme.surfaceRaised : Theme.surfaceHover))

            Behavior on color {
                ColorAnimation { duration: Theme.animFast }
            }
        }
    }

    ColumnLayout {
        id: timelineCol
        anchors.fill: parent
        anchors.leftMargin: 18
        anchors.rightMargin: 18
        anchors.topMargin: 8
        anchors.bottomMargin: 10
        spacing: 8

        Item {
            id: editorTrackContainer
            Layout.fillWidth: true
            implicitHeight: 68

            readonly property real progress: timeline.durationSec > 0
                ? Math.max(0, Math.min(1, timeline.effectivePositionSec / timeline.durationSec))
                : 0

            readonly property real effectiveTrimEndSec: (timeline.trimEndSec > timeline.trimStartSec)
                ? timeline.trimEndSec
                : timeline.durationSec

            readonly property real trimStartRatio: timeline.durationSec > 0
                ? Math.max(0, Math.min(1, timeline.trimStartSec / timeline.durationSec))
                : 0

            readonly property real trimEndRatio: timeline.durationSec > 0
                ? Math.max(trimStartRatio, Math.min(1, effectiveTrimEndSec / timeline.durationSec))
                : 1

            Item {
                id: rulerBar
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: 20

                Repeater {
                    model: 21

                    delegate: Item {
                        id: tickItem

                        required property int index
                        readonly property real ratio: tickItem.index / 20.0
                        readonly property bool isMajor: (tickItem.index % 5) === 0

                        x: tickItem.index === 20
                            ? Math.max(0, rulerBar.width - 1)
                            : Math.round((rulerBar.width - 1) * tickItem.ratio)
                        y: 0
                        width: 1
                        height: rulerBar.height

                        Rectangle {
                            anchors.bottom: parent.bottom
                            anchors.left: parent.left
                            width: 1
                            height: tickItem.isMajor ? 7 : 4
                            color: tickItem.isMajor ? Theme.mute : Theme.hairlineStrong
                        }

                        Text {
                            visible: tickItem.isMajor && timeline.durationSec > 0
                            text: Theme.formatTimecode(timeline.durationSec * tickItem.ratio)
                            font: appCore.monoFont(9)
                            color: Theme.faint
                            y: 0
                            x: {
                                if (tickItem.index === 0)
                                    return 0
                                if (tickItem.index === 20)
                                    return -implicitWidth + 1
                                return -Math.round(implicitWidth / 2)
                            }
                        }
                    }
                }

                MouseArea {
                    id: rulerMouse
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.PointingHandCursor
                    onEntered: timeline.scrubHovered = true
                    onExited: {
                        if (!trackMouse.containsMouse && !pressed) {
                            timeline.scrubHovered = false
                        }
                    }
                    onPressed: function(mouse) {
                        if (timeline.durationSec <= 0) {
                            return
                        }
                        timeline.scrubbing = true
                        timeline.scrubStarted()
                        timeline.updateScrub(mouse.x, width, true)
                    }
                    onPositionChanged: function(mouse) {
                        timeline.scrubHovered = true
                        timeline.scrubHoverX = Math.max(0, Math.min(editorTrackContainer.width, mouse.x))
                        if (pressed) {
                            timeline.updateScrub(mouse.x, width, false)
                        }
                    }
                    onReleased: function(mouse) {
                        if (timeline.scrubbing) {
                            timeline.updateScrub(mouse.x, width, true)
                            timeline.scrubbing = false
                            timeline.scrubEnded()
                        }
                    }
                    onCanceled: {
                        if (timeline.scrubbing) {
                            scrubSeekTimer.stop()
                            timeline.seekRequested(timeline.scrubSec)
                            timeline.scrubbing = false
                            timeline.scrubEnded()
                        }
                    }
                }

                Repeater {
                    model: timeline.bookmarks

                    delegate: Rectangle {
                        id: bmMarker

                        required property var modelData
                        readonly property real ratio: timeline.durationSec > 0
                            ? Math.max(0, Math.min(1, (bmMarker.modelData.timestampMs / 1000.0) / timeline.durationSec))
                            : 0

                        x: Math.max(0, Math.min(rulerBar.width - width, (rulerBar.width * bmMarker.ratio) - 4))
                        y: 10
                        width: 8
                        height: 8
                        radius: 2
                        rotation: 45
                        color: Theme.statusWarning

                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -4
                            cursorShape: Qt.PointingHandCursor
                            onClicked: timeline.seekRequested(bmMarker.modelData.timestampMs / 1000.0)
                        }
                    }
                }
            }

            Item {
                id: trackBar
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 46

                Rectangle {
                    id: clipTrack
                    anchors.fill: parent
                    radius: 6
                    color: Theme.surfaceCard
                    border.width: Theme.borderWidth
                    border.color: Theme.hairlineStrong
                    clip: true

                    Row {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        height: 26

                        Repeater {
                            model: 12

                            delegate: Rectangle {
                                required property int index
                                width: Math.ceil(clipTrack.width / 12)
                                height: 26
                                color: (index % 2 === 0) ? "#191919" : "#151515"

                                Rectangle {
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    width: 1
                                    color: "#252525"
                                }
                            }
                        }
                    }

                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        y: 26
                        height: 1
                        color: Theme.hairline
                    }

                    Item {
                        id: waveLane
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.topMargin: 27
                        anchors.bottom: parent.bottom

                        Repeater {
                            model: 48

                            delegate: Rectangle {
                                id: waveBar

                                required property int index
                                readonly property real ratio: (waveBar.index + 0.5) / 48.0
                                readonly property bool inTrim: ratio >= editorTrackContainer.trimStartRatio && ratio <= editorTrackContainer.trimEndRatio
                                readonly property int barHeight: 4 + ((waveBar.index * 7 + (waveBar.index % 3) * 5) % 11)

                                x: Math.round(waveLane.width * waveBar.ratio) - 1
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.max(2, Math.floor(waveLane.width / 72))
                                height: waveBar.barHeight
                                radius: 1
                                color: waveBar.inTrim ? Theme.primary : "#333333"
                                opacity: waveBar.inTrim ? 0.55 : 0.75
                            }
                        }
                    }

                    Rectangle {
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        visible: editorTrackContainer.trimStartRatio > 0.001
                        width: parent.width * editorTrackContainer.trimStartRatio
                        color: "#000000"
                        opacity: 0.62
                    }

                    Rectangle {
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        visible: editorTrackContainer.trimEndRatio < 0.999
                        width: parent.width * (1.0 - editorTrackContainer.trimEndRatio)
                        color: "#000000"
                        opacity: 0.62
                    }

                    Rectangle {
                        visible: timeline.slipDragging && timeline.durationSec > 0 && editorTrackContainer.trimEndRatio > editorTrackContainer.trimStartRatio
                        x: parent.width * editorTrackContainer.trimStartRatio
                        width: Math.max(2, parent.width * (editorTrackContainer.trimEndRatio - editorTrackContainer.trimStartRatio))
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        color: Qt.rgba(0.118, 0.843, 0.376, 0.14)
                    }

                    Rectangle {
                        visible: timeline.durationSec > 0 && editorTrackContainer.trimEndRatio > editorTrackContainer.trimStartRatio
                        x: parent.width * editorTrackContainer.trimStartRatio
                        width: Math.max(2, parent.width * (editorTrackContainer.trimEndRatio - editorTrackContainer.trimStartRatio))
                        anchors.top: parent.top
                        height: 2
                        color: Theme.primary
                    }

                    Rectangle {
                        visible: timeline.durationSec > 0 && editorTrackContainer.trimEndRatio > editorTrackContainer.trimStartRatio
                        x: parent.width * editorTrackContainer.trimStartRatio
                        width: Math.max(2, parent.width * (editorTrackContainer.trimEndRatio - editorTrackContainer.trimStartRatio))
                        anchors.bottom: parent.bottom
                        height: 2
                        color: Theme.primary
                    }
                }

                MouseArea {
                    id: trackMouse
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: timeline.slipDragging ? Qt.ClosedHandCursor : Qt.PointingHandCursor
                    onEntered: timeline.scrubHovered = true
                    onExited: {
                        if (!rulerMouse.containsMouse && !pressed) {
                            timeline.scrubHovered = false
                        }
                    }
                    onPressed: function(mouse) {
                        if ((mouse.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) !== 0 && timeline.beginRangeSlip(mouse.x)) {
                            return
                        }
                        if (timeline.durationSec <= 0) {
                            return
                        }
                        timeline.scrubbing = true
                        timeline.scrubStarted()
                        timeline.updateScrub(mouse.x, width, true)
                    }
                    onPositionChanged: function(mouse) {
                        timeline.scrubHovered = true
                        timeline.scrubHoverX = Math.max(0, Math.min(editorTrackContainer.width, mouse.x))
                        if (pressed) {
                            if (timeline.slipDragging) {
                                timeline.updateRangeSlip(mouse.x)
                            } else {
                                timeline.updateScrub(mouse.x, width, false)
                            }
                        }
                    }
                    onReleased: function(mouse) {
                        if (timeline.slipDragging) {
                            timeline.endRangeSlip()
                        } else if (timeline.scrubbing) {
                            timeline.updateScrub(mouse.x, width, true)
                            timeline.scrubbing = false
                            timeline.scrubEnded()
                        }
                    }
                    onCanceled: {
                        if (timeline.slipDragging) {
                            timeline.endRangeSlip()
                        } else if (timeline.scrubbing) {
                            scrubSeekTimer.stop()
                            timeline.seekRequested(timeline.scrubSec)
                            timeline.scrubbing = false
                            timeline.scrubEnded()
                        }
                    }
                }

                Rectangle {
                    id: startHandle

                    visible: timeline.durationSec > 0 && trackBar.width > 0
                    width: 12
                    height: parent.height
                    x: trackBar.width > 0
                        ? Math.max(0, Math.min(trackBar.width * editorTrackContainer.trimEndRatio - width, (trackBar.width * editorTrackContainer.trimStartRatio) - 2))
                        : 0
                    radius: 4
                    color: (startHandleMouse.containsMouse || startHandleMouse.pressed || timeline.slipDragging) ? Theme.primaryHover : Theme.primary

                    Rectangle {
                        anchors.centerIn: parent
                        width: 2
                        height: 18
                        radius: 1
                        color: Theme.textOnPrimary
                    }

                    MouseArea {
                        id: startHandleMouse
                        anchors.fill: parent
                        anchors.margins: -4
                        hoverEnabled: true
                        preventStealing: true
                        cursorShape: timeline.slipDragging ? Qt.ClosedHandCursor : Qt.SizeHorCursor
                        function applyHandleX(mouseX) {
                            var pt = Qt.point(0, 0)
                            var ratio = 0
                            var sec = 0
                            var maxSec = 0
                            if (timeline.durationSec <= 0 || trackBar.width <= 0)
                                return
                            pt = startHandleMouse.mapToItem(trackBar, mouseX, 0)
                            ratio = Math.max(0, Math.min(1, pt.x / trackBar.width))
                            maxSec = Math.max(0, editorTrackContainer.effectiveTrimEndSec - 0.2)
                            sec = Math.min(ratio * timeline.durationSec, maxSec)
                            timeline.setTrimStartRequested(sec)
                        }
                        onPressed: function(mouse) {
                            var pt = startHandleMouse.mapToItem(trackBar, mouse.x, 0)
                            if ((mouse.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) !== 0 && timeline.beginRangeSlip(pt.x)) {
                                return
                            }
                            applyHandleX(mouse.x)
                        }
                        onPositionChanged: function(mouse) {
                            var pt = Qt.point(0, 0)
                            if (!pressed)
                                return
                            if (timeline.slipDragging) {
                                pt = startHandleMouse.mapToItem(trackBar, mouse.x, 0)
                                timeline.updateRangeSlip(pt.x)
                                return
                            }
                            applyHandleX(mouse.x)
                        }
                        onReleased: if (timeline.slipDragging) timeline.endRangeSlip()
                        onCanceled: if (timeline.slipDragging) timeline.endRangeSlip()
                    }
                }

                Rectangle {
                    id: endHandle

                    visible: timeline.durationSec > 0 && trackBar.width > 0
                    width: 12
                    height: parent.height
                    x: trackBar.width > 0
                        ? Math.max(startHandle.x + startHandle.width, Math.min(trackBar.width - width, (trackBar.width * editorTrackContainer.trimEndRatio) - width + 2))
                        : 0
                    radius: 4
                    color: (endHandleMouse.containsMouse || endHandleMouse.pressed || timeline.slipDragging) ? Theme.primaryHover : Theme.primary

                    Rectangle {
                        anchors.centerIn: parent
                        width: 2
                        height: 18
                        radius: 1
                        color: Theme.textOnPrimary
                    }

                    MouseArea {
                        id: endHandleMouse
                        anchors.fill: parent
                        anchors.margins: -4
                        hoverEnabled: true
                        preventStealing: true
                        cursorShape: timeline.slipDragging ? Qt.ClosedHandCursor : Qt.SizeHorCursor
                        function applyHandleX(mouseX) {
                            var pt = Qt.point(0, 0)
                            var ratio = 0
                            var sec = 0
                            var minSec = 0
                            if (timeline.durationSec <= 0 || trackBar.width <= 0)
                                return
                            pt = endHandleMouse.mapToItem(trackBar, mouseX, 0)
                            ratio = Math.max(0, Math.min(1, pt.x / trackBar.width))
                            minSec = Math.min(timeline.durationSec, timeline.trimStartSec + 0.2)
                            sec = Math.max(ratio * timeline.durationSec, minSec)
                            timeline.setTrimEndRequested(sec)
                        }
                        onPressed: function(mouse) {
                            var pt = endHandleMouse.mapToItem(trackBar, mouse.x, 0)
                            if ((mouse.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) !== 0 && timeline.beginRangeSlip(pt.x)) {
                                return
                            }
                            applyHandleX(mouse.x)
                        }
                        onPositionChanged: function(mouse) {
                            var pt = Qt.point(0, 0)
                            if (!pressed)
                                return
                            if (timeline.slipDragging) {
                                pt = endHandleMouse.mapToItem(trackBar, mouse.x, 0)
                                timeline.updateRangeSlip(pt.x)
                                return
                            }
                            applyHandleX(mouse.x)
                        }
                        onReleased: if (timeline.slipDragging) timeline.endRangeSlip()
                        onCanceled: if (timeline.slipDragging) timeline.endRangeSlip()
                    }
                }
            }

            Rectangle {
                visible: !timeline.slipDragging && timeline.scrubHovered && timeline.durationSec > 0 && !startHandleMouse.pressed && !endHandleMouse.pressed
                x: Math.round(Math.max(0, Math.min(editorTrackContainer.width - 1, timeline.scrubHoverX)))
                y: 20
                width: 1
                height: trackBar.height
                color: Theme.mute
                opacity: 0.65
            }

            Rectangle {
                id: hoverTcPill
                visible: !timeline.slipDragging && timeline.scrubHovered && timeline.durationSec > 0 && !startHandleMouse.pressed && !endHandleMouse.pressed
                x: Math.round(Math.max(0, Math.min(editorTrackContainer.width - width, timeline.scrubHoverX - (width / 2))))
                y: -18
                implicitWidth: hoverTcText.implicitWidth + 12
                implicitHeight: hoverTcText.implicitHeight + 6
                radius: 4
                color: Theme.surfaceRaised
                border.width: Theme.borderWidth
                border.color: Theme.hairlineStrong
                z: 5

                Text {
                    id: hoverTcText
                    anchors.centerIn: parent
                    text: editorTrackContainer.width > 0
                        ? Theme.formatTimecode((timeline.scrubHoverX / editorTrackContainer.width) * timeline.durationSec)
                        : "00:00.0"
                    font: appCore.monoFont(10, false, 0.0, true)
                    color: Theme.ink
                }
            }

            Rectangle {
                id: playheadNeedle
                x: Math.round(Math.max(0, Math.min(editorTrackContainer.width - 2, (editorTrackContainer.width * editorTrackContainer.progress) - 1)))
                y: 6
                width: 2
                height: editorTrackContainer.height - 6
                color: Theme.ink

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: -2
                    width: 10
                    height: 10
                    radius: 3
                    color: Theme.ink
                }
            }
        }

        GridLayout {
            id: transportBar

            readonly property real trimZoneWidth: trimInBtn.implicitWidth + trimOutBtn.implicitWidth
                + trimBadgePill.implicitWidth + trimResetBtn.implicitWidth + 15
            readonly property bool singleRow: playZone.implicitWidth + trimZoneWidth + audioZone.implicitWidth + 24 <= timelineCol.width
            readonly property bool stacked: !singleRow && playZone.implicitWidth + audioZone.implicitWidth + 12 > timelineCol.width

            Layout.fillWidth: true
            columns: singleRow ? 3 : (stacked ? 1 : 2)
            columnSpacing: 12
            rowSpacing: 6

            RowLayout {
                id: playZone
                Layout.row: 0
                Layout.column: 0
                Layout.alignment: Qt.AlignVCenter | Qt.AlignLeft
                spacing: 5

                PrimaryTransportBtn {
                    isPause: timeline.playing
                    text: timeline.playing ? qsTr("Duraklat") : qsTr("Oynat")
                    tipText: qsTr("Oynat / Duraklat (Boşluk)")
                    onClicked: timeline.togglePlayPauseRequested()
                }

                TransportBtn {
                    text: qsTr("-1 Kare")
                    tipText: qsTr("Önceki kare (Sol Ok / ,)")
                    onClicked: timeline.stepBackwardRequested()
                }

                TransportBtn {
                    text: qsTr("+1 Kare")
                    tipText: qsTr("Sonraki kare (Sağ Ok / .)")
                    onClicked: timeline.stepForwardRequested()
                }

                Item {
                    implicitWidth: tcLabel.implicitWidth + 6
                    implicitHeight: 28

                    Text {
                        id: tcLabel
                        anchors.centerIn: parent
                        text: Theme.formatTimecode(timeline.effectivePositionSec) + " / " + Theme.formatTimecode(timeline.durationSec)
                        font: appCore.monoFont(11, false, 0.0, true)
                        color: Theme.body
                    }
                }
            }

            RowLayout {
                Layout.row: transportBar.singleRow ? 0 : 1
                Layout.column: transportBar.singleRow ? 1 : 0
                Layout.columnSpan: transportBar.columns === 2 ? 2 : 1
                Layout.alignment: Qt.AlignVCenter | (transportBar.singleRow ? Qt.AlignHCenter : Qt.AlignLeft)
                spacing: 5

                TransportBtn {
                    id: trimInBtn
                    text: qsTr("[ Başlangıç")
                    active: timeline.trimStartSec > 0.05
                    tipText: qsTr("Kırpma başlangıcını geçerli konuma ayarla (I)")
                    onClicked: {
                        var pos = timeline.effectivePositionSec
                        if (timeline.durationSec > 0.3 &&
                            timeline.trimEndSec > 0 &&
                            pos >= timeline.trimEndSec - 0.2 &&
                            pos < timeline.durationSec - 0.2) {
                            timeline.setTrimRangeRequested(pos, timeline.durationSec)
                        } else {
                            timeline.setTrimStartRequested(pos)
                        }
                    }
                }

                TransportBtn {
                    id: trimOutBtn
                    text: qsTr("Bitiş ]")
                    active: timeline.durationSec > 0 && timeline.trimEndSec > 0 && timeline.trimEndSec < timeline.durationSec - 0.05
                    tipText: qsTr("Kırpma bitişini geçerli konuma ayarla (O)")
                    onClicked: {
                        var pos = timeline.effectivePositionSec
                        if (pos <= 0.2) {
                            return
                        }
                        if (pos <= timeline.trimStartSec + 0.2) {
                            timeline.setTrimRangeRequested(0, pos)
                        } else {
                            timeline.setTrimEndRequested(pos)
                        }
                    }
                }

                Rectangle {
                    id: trimBadgePill
                    visible: timeline.hasTrimRange
                    implicitHeight: 28
                    implicitWidth: trimBadgeLabel.implicitWidth + 14
                    radius: Theme.pillRadius
                    color: Theme.primarySubtle
                    border.width: Theme.borderWidth
                    border.color: Qt.rgba(0.118, 0.843, 0.376, 0.32)

                    HoverHandler {
                        id: trimBadgeHover
                    }

                    DarkToolTip {
                        targetHovered: trimBadgeHover.hovered
                        preferAbove: true
                        text: qsTr("Ctrl veya Shift ile sürükleyerek aralığı kaydır")
                    }

                    Text {
                        id: trimBadgeLabel
                        anchors.centerIn: parent
                        text: qsTr("Seçili: %1").arg(Theme.formatTimecode(Math.max(0, timeline.trimEndSec - timeline.trimStartSec)))
                        font: appCore.monoFont(11, false, 0.0, true)
                        color: Theme.primary
                    }
                }

                TransportBtn {
                    id: trimResetBtn
                    visible: timeline.hasTrimRange
                    text: qsTr("Sıfırla")
                    onClicked: timeline.resetTrimRequested()
                }
            }

            RowLayout {
                id: audioZone
                Layout.row: transportBar.stacked ? 2 : 0
                Layout.column: transportBar.singleRow ? 2 : (transportBar.stacked ? 0 : 1)
                Layout.alignment: Qt.AlignVCenter | (transportBar.stacked ? Qt.AlignLeft : Qt.AlignRight)
                spacing: 5

                TransportBtn {
                    text: (Math.abs(timeline.playbackSpeed - 1.0) < 0.01 ? "1x" : timeline.playbackSpeed.toFixed(2).replace(/0$/, "") + "x")
                    active: Math.abs(timeline.playbackSpeed - 1.0) >= 0.01
                    tipText: qsTr("Oynatma hızını değiştir")
                    onClicked: timeline.cycleSpeedRequested()
                }

                TransportBtn {
                    text: timeline.muted || timeline.volume <= 0 ? qsTr("Sessiz") : qsTr("Ses")
                    active: timeline.muted
                    tipText: qsTr("Sesi kapat / aç (M)")
                    onClicked: timeline.toggleMuteRequested()
                }

                DarkSlider {
                    id: volSlider
                    Layout.preferredWidth: 82
                    handleDiameter: 12
                    from: 0
                    to: 100
                    stepSize: 1
                    fillColor: timeline.muted ? Theme.faint : Theme.primary

                    Binding {
                        target: volSlider
                        property: "value"
                        value: timeline.muted ? 0 : timeline.volume
                        when: !volSlider.pressed
                        restoreMode: Binding.RestoreNone
                    }

                    onMoved: timeline.volumeChangedRequested(Math.round(value))
                }

                TransportBtn {
                    enabled: timeline.bookmarks.length > 0
                    text: "‹"
                    tipText: qsTr("Önceki yer imi")
                    onClicked: timeline.prevBookmarkRequested(timeline.positionSec)
                }

                TransportBtn {
                    text: qsTr("+ Yer İmi")
                    tipText: qsTr("Geçerli konuma yer imi ekle (B)")
                    onClicked: timeline.addBookmarkRequested(timeline.positionSec)
                }

                TransportBtn {
                    enabled: timeline.bookmarks.length > 0
                    text: "›"
                    tipText: qsTr("Sonraki yer imi")
                    onClicked: timeline.nextBookmarkRequested(timeline.positionSec)
                }
            }
        }
    }
}
