pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Fragman.UI

Window {
    id: win

    property url source: ""
    property string clipTitle: ""
    property real startPosition: 0
    property real startSpeed: 1
    property real startVolume: 100
    property bool startMuted: false
    property bool started: false
    property bool controlsShown: true
    property int restoreVisibility: Window.Windowed
    readonly property bool isFullscreen: win.visibility === Window.FullScreen

    signal closed()

    function toggleFullscreen() {
        if (!win.isFullscreen) {
            win.restoreVisibility = win.visibility === Window.Maximized ? Window.Maximized : Window.Windowed
            win.showFullScreen()
        } else if (win.restoreVisibility === Window.Maximized) {
            win.showMaximized()
        } else {
            win.showNormal()
        }
    }

    function wake() {
        win.controlsShown = true
        idle.restart()
    }

    objectName: "popoutPlayerWindow"
    width: 960
    height: 540
    minimumWidth: 480
    minimumHeight: 270
    visible: true
    color: Theme.canvas
    title: win.clipTitle

    Component.onCompleted: {
        win.raise()
        win.requestActivate()
    }
    onClosing: function(close) {
        player.stop()
        close.accepted = true
        win.closed()
    }

    Timer {
        id: idle
        interval: 2000
        running: true
        onTriggered: win.controlsShown = !player.playing || controlsHover.hovered || bar.dragging
    }

    Shortcut { sequences: windowKeys.keys.play; onActivated: playPulse.toggle(player) }
    Shortcut { sequences: windowKeys.keys.fullscreen; onActivated: win.toggleFullscreen() }
    Shortcut { sequences: windowKeys.keys.mute; onActivated: player.muted = !player.muted }
    Shortcut { sequences: windowKeys.keys.frameBack; onActivated: player.stepFrameBackward() }
    Shortcut { sequences: windowKeys.keys.frameForward; onActivated: player.stepFrameForward() }
    Shortcut { sequences: windowKeys.keys.resetZoom; onActivated: player.resetZoomPan() }
    Shortcut {
        sequences: ["Escape"]
        onActivated: win.isFullscreen ? win.toggleFullscreen() : win.close()
    }

    MpvItem {
        id: player
        anchors.fill: parent
        hwdecDisabled: appCore.shouldDisableHwDecode
        source: win.source
        trimRangeActive: editorController.hasTrimRange
        trimStartSec: editorController.trimStartMs / 1000.0
        trimEndSec: editorController.trimEndMs / 1000.0
        onPlayingChanged: win.wake()
        onLoadedChanged: {
            if (!loaded || win.started)
                return
            win.started = true
            playbackSpeed = win.startSpeed
            volume = win.startVolume
            muted = win.startMuted
            if (win.startPosition > 0.1)
                seek(win.startPosition)
            play()
        }
    }

    ZoomArea {
        anchors.fill: parent
        target: player
        cursorShape: win.controlsShown ? Qt.ArrowCursor : Qt.BlankCursor
        onMouseXChanged: win.wake()
        onMouseYChanged: win.wake()
        onTapped: clicks.click(mouseX, mouseY)
    }

    ClickCounter {
        id: clicks
        onSingle: playPulse.toggle(player)
        onTwice: win.toggleFullscreen()
    }

    PlayPulse { id: playPulse }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: controls.height + 90
        opacity: controls.opacity
        gradient: Gradient {
            GradientStop { position: 0.0; color: "transparent" }
            GradientStop { position: 1.0; color: Theme.canvas }
        }
    }

    ColumnLayout {
        id: controls
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 20
        spacing: 30
        visible: opacity > 0
        opacity: win.controlsShown ? 1 : 0

        Behavior on opacity { NumberAnimation { duration: 160 } }

        HoverHandler {
            id: controlsHover
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignBottom
                text: win.clipTitle
                font: appCore.titleFont(34)
                color: Theme.ink
                elide: Text.ElideRight
            }
            Text {
                textFormat: Text.PlainText
                rightPadding: 8
                text: bar.timeText(player.position * 1000) + " / " + bar.timeText(player.duration * 1000)
                font.family: Theme.fontSans
                font.pixelSize: 15
                font.features: ({ "tnum": 1 })
                color: Theme.ink
            }
            StageButton {
                visible: player.zoomLevel > 1.01
                text: qsTr("%%1").arg(Math.round(player.zoomLevel * 100))
                tip: qsTr("Yakınlaştırmayı sıfırla (0)")
                onClicked: player.resetZoomPan()
            }
            StageButton {
                glyph: player.muted ? "muted" : "volume"
                tip: player.muted ? qsTr("Sesi aç") : qsTr("Sesi kapat, tekerlekle ayarla")
                onClicked: player.muted = !player.muted

                WheelHandler {
                    onWheel: function(event) {
                        player.volume = Math.max(0, Math.min(100, player.volume + event.angleDelta.y / 24))
                    }
                }
            }
            StageButton {
                glyph: win.isFullscreen ? "window" : "full"
                tip: (win.isFullscreen ? qsTr("Tam ekrandan çık") : qsTr("Tam ekran")) + windowKeys.tips.fullscreen
                onClicked: win.toggleFullscreen()
            }
            StageButton {
                primary: true
                glyph: player.playing ? "pause" : "play"
                tip: player.playing ? qsTr("Duraklat") : qsTr("Oynat")
                onClicked: playPulse.toggle(player)
            }
        }

        TrimBar {
            id: bar
            Layout.fillWidth: true
            durationMs: player.duration * 1000
            positionMs: player.position * 1000
            startMs: editorController.trimStartMs
            endMs: editorController.trimEndMs
            hasRange: editorController.hasTrimRange
            onHoveredChanged: if (hovered) player.prepareScrub()
            onSeekRequested: function(ms, settled) {
                player.scrub(ms / 1000, settled)
            }
            onRangeRequested: function(startMs, endMs) {
                editorController.setTrimRangeMs(Math.round(startMs), Math.round(endMs))
            }
            onRangeCleared: editorController.resetTrim()
        }
    }
}
