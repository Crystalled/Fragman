pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ClipStudio.UI

Item {
    id: view

    property int cardRadius: 8
    property int controlRadius: 8
    property real imageZoom: 1.0
    property real imagePanX: 0.0
    property real imagePanY: 0.0
    property int resizeWidth: 1920
    property int resizeHeight: 1080
    property bool lockAspect: true
    property real resizeAspect: 16.0 / 9.0
    property string savedNotice: ""
    property string exportMode: "lossless"
    property int exportTargetMb: 20
    readonly property bool exportGpuFast: configManager ? configManager.exportUseGpuFast : false
    property string animatedFormat: "webp"
    property int animatedFps: 15
    property string exportNotice: ""
    property string exportError: ""
    property string activeCropPreset: ""
    property bool isFullscreen: false
    property bool popoutActive: false
    property url popoutUrl: ""
    property string popoutTitle: ""
    property real popoutInitialPos: 0
    property real popoutInitialSpeed: 1.0
    property real popoutInitialVol: 100
    property bool popoutInitialMuted: false
    property bool resumePlaybackAfterScrub: false

    readonly property MpvItem player: mpvLoader.item as MpvItem

    signal toggleFullscreenRequested()

    readonly property bool textInputFocused: {
        var focusItem = view.Window.activeFocusItem
        return focusItem !== null && focusItem !== undefined && focusItem.acceptableInput !== undefined
    }

    readonly property bool shortcutsActive: view.visible && editorController.mediaId > 0 && !view.textInputFocused

    readonly property real activeZoom: editorController.isVideo && view.player
        ? view.player.zoomLevel
        : view.imageZoom

    function cyclePlaybackSpeed() {
        var steps = [1.0, 0.5, 0.25, 1.5, 2.0]
        var cur = view.player ? view.player.playbackSpeed : 1.0
        var nextIdx = 0
        if (!view.player)
            return
        for (let i = 0; i < steps.length; ++i) {
            if (Math.abs(steps[i] - cur) < 0.05) {
                nextIdx = (i + 1) % steps.length
                break
            }
        }
        view.player.playbackSpeed = steps[nextIdx]
    }

    function resetAllZoom() {
        if (editorController.isVideo && view.player) {
            view.player.resetZoomPan()
        }
        view.imageZoom = 1.0
        view.imagePanX = 0.0
        view.imagePanY = 0.0
    }

    function syncResizeFromCrop() {
        var r = editorController.cropPixelRect
        if (r.width > 0 && r.height > 0) {
            view.resizeWidth = r.width
            view.resizeHeight = r.height
        } else if (editorController.width > 0 && editorController.height > 0) {
            view.resizeWidth = editorController.width
            view.resizeHeight = editorController.height
        }
        view.resizeAspect = view.resizeWidth / Math.max(1, view.resizeHeight)
    }

    function scaleResizeFromCrop(factor) {
        var r = editorController.cropPixelRect
        view.syncResizeFromCrop()
        view.resizeWidth = Math.max(16, Math.round(r.width * factor))
        view.resizeHeight = Math.max(16, Math.round(r.height * factor))
    }

    function openPopoutPlayer() {
        if (!editorController.isVideo || !editorController.fileUrl)
            return
        view.resumePlaybackAfterScrub = false
        if (view.player) {
            view.popoutInitialPos = view.player.position
            view.popoutInitialSpeed = view.player.playbackSpeed
            view.popoutInitialVol = view.player.volume
            view.popoutInitialMuted = view.player.muted
            view.player.pause()
        } else {
            view.popoutInitialPos = 0
            view.popoutInitialSpeed = 1.0
            view.popoutInitialVol = 100
            view.popoutInitialMuted = false
        }
        view.popoutUrl = editorController.fileUrl
        view.popoutTitle = editorController.fileName
        if (view.popoutActive && popoutLoader.item) {
            popoutLoader.item.showNormal()
            popoutLoader.item.raise()
            popoutLoader.item.requestActivate()
        } else {
            view.popoutActive = true
        }
    }

    Component.onCompleted: view.syncResizeFromCrop()
    Component.onDestruction: {
        view.resumePlaybackAfterScrub = false
        view.popoutActive = false
    }
    onVisibleChanged: {
        if (!visible) {
            view.resumePlaybackAfterScrub = false
        }
    }

    Connections {
        target: editorController
        function onMediaChanged() {
            view.popoutActive = false
            view.resumePlaybackAfterScrub = false
            view.savedNotice = ""
            view.exportNotice = ""
            view.exportError = ""
            view.activeCropPreset = ""
            view.resetAllZoom()
            view.syncResizeFromCrop()
        }
        function onCropChanged() {
            if (editorController.cropEnabled && view.activeZoom > 1.01) {
                view.resetAllZoom()
            }
            view.syncResizeFromCrop()
        }
        function onScreenshotEditedSaved(filePath) {
            if (editorController.isScreenshot && filePath === editorController.filePath) {
                screenshotImage.source = ""
                screenshotImage.source = Qt.binding(function() {
                    return editorController.isScreenshot ? editorController.fileUrl : ""
                })
            }
        }
    }

    Connections {
        target: exportQueue
        function onJobCompleted(jobId, outputPath) {
            view.exportError = ""
        }
        function onJobFailed(jobId, errorMessage) {
            view.exportError = errorMessage
            view.exportNotice = ""
        }
    }

    Shortcut {
        sequences: ["Space"]
        enabled: view.shortcutsActive && editorController.isVideo
        context: Qt.WindowShortcut
        onActivated: {
            if (view.player) {
                let willPlay = !view.player.playing
                view.player.togglePlayPause()
                playFeedbackOverlay.trigger(willPlay)
            }
        }
    }
    Shortcut {
        sequences: ["Alt+Left", "PgUp"]
        enabled: view.shortcutsActive && editorController.hasPreviousMedia
        context: Qt.WindowShortcut
        onActivated: editorController.openPreviousMedia()
    }
    Shortcut {
        sequences: ["Alt+Right", "PgDown"]
        enabled: view.shortcutsActive && editorController.hasNextMedia
        context: Qt.WindowShortcut
        onActivated: editorController.openNextMedia()
    }
    Shortcut {
        sequences: ["Left", ","]
        enabled: view.shortcutsActive && editorController.isVideo
        context: Qt.WindowShortcut
        onActivated: if (view.player) view.player.stepFrameBackward()
    }
    Shortcut {
        sequences: ["Right", "."]
        enabled: view.shortcutsActive && editorController.isVideo
        context: Qt.WindowShortcut
        onActivated: if (view.player) view.player.stepFrameForward()
    }
    Shortcut {
        sequences: ["I"]
        enabled: view.shortcutsActive && editorController.isVideo
        context: Qt.WindowShortcut
        onActivated: {
            if (!view.player)
                return
            var posMs = Math.round(view.player.position * 1000)
            if (editorController.durationMs > 300 &&
                posMs >= editorController.trimEndMs - 200 &&
                posMs < editorController.durationMs - 200) {
                editorController.setTrimRangeMs(posMs, editorController.durationMs)
            } else {
                editorController.setTrimStartMs(posMs)
            }
        }
    }
    Shortcut {
        sequences: ["O"]
        enabled: view.shortcutsActive && editorController.isVideo
        context: Qt.WindowShortcut
        onActivated: {
            if (!view.player)
                return
            var posMs = Math.round(view.player.position * 1000)
            if (posMs <= 200)
                return
            if (posMs <= editorController.trimStartMs + 200) {
                editorController.setTrimRangeMs(0, posMs)
            } else {
                editorController.setTrimEndMs(posMs)
            }
        }
    }
    Shortcut {
        sequences: ["M"]
        enabled: view.shortcutsActive && editorController.isVideo
        context: Qt.WindowShortcut
        onActivated: if (view.player) view.player.muted = !view.player.muted
    }
    Shortcut {
        sequences: ["B"]
        enabled: view.shortcutsActive && editorController.isVideo
        context: Qt.WindowShortcut
        onActivated: if (view.player) editorController.addBookmark(Math.round(view.player.position * 1000))
    }
    Shortcut {
        sequences: ["0"]
        enabled: view.shortcutsActive
        context: Qt.WindowShortcut
        onActivated: view.resetAllZoom()
    }
    Shortcut {
        sequences: ["F"]
        enabled: view.shortcutsActive
        context: Qt.WindowShortcut
        onActivated: view.toggleFullscreenRequested()
    }

    component NumberField: TextField {
        id: numField

        property int modelValue: 0

        implicitHeight: 34
        text: String(modelValue)
        font: appCore.monoFont(12)
        color: Theme.ink
        verticalAlignment: TextInput.AlignVCenter
        leftPadding: 12
        rightPadding: 12
        selectByMouse: true
        onActiveFocusChanged: {
            if (!activeFocus)
                text = Qt.binding(function() { return String(numField.modelValue) })
        }

        Keys.onShortcutOverride: function(event) { event.accepted = event.key === Qt.Key_Escape }
        Keys.onEscapePressed: focus = false
        Keys.onReturnPressed: focus = false
        Keys.onEnterPressed: focus = false

        background: Rectangle {
            radius: Theme.pillRadius
            color: Theme.surfaceHover
            border.width: numField.activeFocus ? Theme.borderWidth : 0
            border.color: Theme.primary
        }
    }

    component PanelBtn: Button {
        id: pBtn

        property bool active: false

        implicitHeight: 30
        leftPadding: 14
        rightPadding: 14

        HoverHandler {
            cursorShape: pBtn.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        contentItem: Text {
            text: pBtn.text
            font.family: Theme.fontSans
            font.pixelSize: 11
            font.weight: Font.Bold
            color: !pBtn.enabled
                ? Theme.faint
                : (pBtn.active ? Theme.textOnPrimary : Theme.ink)
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            radius: Theme.pillRadius
            color: pBtn.active
                ? Theme.ink
                : (pBtn.down
                    ? Theme.surfacePressed
                    : (pBtn.hovered ? Theme.surfaceRaised : Theme.surfaceHover))

            Behavior on color {
                ColorAnimation { duration: Theme.animFast }
            }
        }
    }

    component PrimaryActionBtn: Button {
        id: paBtn

        implicitHeight: 38
        leftPadding: 18
        rightPadding: 18

        HoverHandler {
            cursorShape: paBtn.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        contentItem: Text {
            text: paBtn.text
            font.family: Theme.fontSans
            font.pixelSize: 13
            font.weight: Font.Bold
            color: paBtn.enabled ? Theme.textOnPrimary : Theme.faint
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            radius: Theme.pillRadius
            color: !paBtn.enabled
                ? Theme.surfacePressed
                : (paBtn.down ? Theme.primaryPressed : (paBtn.hovered ? Theme.primaryHover : Theme.primary))

            Behavior on color {
                ColorAnimation { duration: Theme.animFast }
            }
        }
    }

    component EdgeNavBtn: Button {
        id: navBtn

        property bool isNext: false
        property string tipText: ""

        implicitWidth: 44
        implicitHeight: 44
        padding: 0

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }

        DarkToolTip {
            targetHovered: navBtn.hovered && navBtn.tipText.length > 0
            preferAbove: true
            text: navBtn.tipText
        }

        background: Rectangle {
            radius: 22
            color: navBtn.down
                ? Qt.rgba(0.18, 0.18, 0.18, 0.94)
                : (navBtn.hovered ? Qt.rgba(0.15, 0.15, 0.15, 0.92) : Qt.rgba(0.07, 0.07, 0.07, 0.72))
            border.width: 1
            border.color: navBtn.hovered ? Qt.rgba(0.118, 0.843, 0.376, 0.72) : Qt.rgba(1.0, 1.0, 1.0, 0.18)
            scale: navBtn.down ? 0.94 : (navBtn.hovered ? 1.05 : 1.0)

            Behavior on color {
                ColorAnimation { duration: Theme.animFast }
            }
            Behavior on border.color {
                ColorAnimation { duration: Theme.animFast }
            }
            Behavior on scale {
                NumberAnimation { duration: 100; easing.type: Easing.OutCubic }
            }
        }

        contentItem: Item {
            Canvas {
                id: chevronCanvas
                anchors.centerIn: parent
                width: 18
                height: 18
                property bool accentActive: navBtn.hovered
                property bool nextArrow: navBtn.isNext
                onAccentActiveChanged: requestPaint()
                onNextArrowChanged: requestPaint()
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    ctx.strokeStyle = accentActive ? "#1ED760" : "#FFFFFF"
                    ctx.lineWidth = 2.2
                    ctx.lineCap = "round"
                    ctx.lineJoin = "round"
                    ctx.beginPath()
                    if (nextArrow) {
                        ctx.moveTo(6.5, 4.0)
                        ctx.lineTo(12.0, 9.0)
                        ctx.lineTo(6.5, 14.0)
                    } else {
                        ctx.moveTo(11.5, 4.0)
                        ctx.lineTo(6.0, 9.0)
                        ctx.lineTo(11.5, 14.0)
                    }
                    ctx.stroke()
                }
            }
        }
    }

    component FullscreenIconBtn: Button {
        id: fsIconBtn

        property bool activeFullscreen: false
        property bool preferAboveTip: true
        property string tipText: ""

        implicitWidth: 36
        implicitHeight: 36
        padding: 0
        focusPolicy: Qt.NoFocus

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }

        DarkToolTip {
            targetHovered: fsIconBtn.hovered && fsIconBtn.tipText.length > 0
            preferAbove: fsIconBtn.preferAboveTip
            text: fsIconBtn.tipText
        }

        contentItem: Item {
            Canvas {
                anchors.centerIn: parent
                width: 18
                height: 18
                property bool hoverActive: fsIconBtn.hovered
                property bool fsState: fsIconBtn.activeFullscreen
                onHoverActiveChanged: requestPaint()
                onFsStateChanged: requestPaint()
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    ctx.strokeStyle = hoverActive ? "#1ED760" : "#FFFFFF"
                    ctx.lineWidth = 2.0
                    ctx.lineCap = "round"
                    ctx.lineJoin = "round"
                    ctx.beginPath()
                    if (fsState) {
                        ctx.moveTo(3, 7);  ctx.lineTo(7, 7);  ctx.lineTo(7, 3)
                        ctx.moveTo(11, 3); ctx.lineTo(11, 7); ctx.lineTo(15, 7)
                        ctx.moveTo(15, 11); ctx.lineTo(11, 11); ctx.lineTo(11, 15)
                        ctx.moveTo(7, 15); ctx.lineTo(7, 11); ctx.lineTo(3, 11)
                    } else {
                        ctx.moveTo(3, 7);  ctx.lineTo(3, 3);  ctx.lineTo(7, 3)
                        ctx.moveTo(11, 3); ctx.lineTo(15, 3); ctx.lineTo(15, 7)
                        ctx.moveTo(15, 11); ctx.lineTo(15, 15); ctx.lineTo(11, 15)
                        ctx.moveTo(7, 15); ctx.lineTo(3, 15); ctx.lineTo(3, 11)
                    }
                    ctx.stroke()
                }
            }
        }

        background: Rectangle {
            radius: 8
            color: fsIconBtn.down
                ? Qt.rgba(0.18, 0.18, 0.18, 0.94)
                : (fsIconBtn.hovered ? Qt.rgba(0.14, 0.14, 0.14, 0.92) : Qt.rgba(0.06, 0.06, 0.06, 0.78))
            border.width: 1
            border.color: fsIconBtn.hovered ? Qt.rgba(0.118, 0.843, 0.376, 0.80) : Qt.rgba(1.0, 1.0, 1.0, 0.18)

            Behavior on color {
                ColorAnimation { duration: Theme.animFast }
            }
            Behavior on border.color {
                ColorAnimation { duration: Theme.animFast }
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Rectangle {
                visible: !view.isFullscreen
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                color: Theme.surface

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 18
                    anchors.rightMargin: 18
                    spacing: 8

                    Text {
                        text: editorController.gameName + "  ·  " + editorController.width + "×" + editorController.height
                        font.family: Theme.fontSans
                        font.pixelSize: 12
                        font.weight: Font.Medium
                        color: Theme.mute
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }

                    Rectangle {
                        visible: editorController.mediaTotalCount > 1
                        implicitHeight: 26
                        implicitWidth: navCounterLabel.implicitWidth + 16
                        radius: Theme.pillRadius
                        color: Theme.surfaceElevated

                        Text {
                            id: navCounterLabel
                            anchors.centerIn: parent
                            text: editorController.mediaPositionIndex + " / " + editorController.mediaTotalCount
                            font: appCore.monoFont(11, false, 0.0, true)
                            color: Theme.mute
                        }
                    }

                    Rectangle {
                        implicitHeight: 26
                        implicitWidth: zoomLabel.implicitWidth + 16
                        radius: Theme.pillRadius
                        color: Theme.surfaceElevated

                        Text {
                            id: zoomLabel
                            anchors.centerIn: parent
                            text: Math.round(view.activeZoom * 100) + "%"
                            font: appCore.monoFont(11, false, 0.0, true)
                            color: Theme.ink
                        }
                    }

                    PanelBtn {
                        text: qsTr("Yakınlaştırmayı Sıfırla")
                        enabled: view.activeZoom > 1.01
                        onClicked: view.resetAllZoom()
                    }

                    PanelBtn {
                        active: editorController.favorite
                        text: editorController.favorite ? "★ " + qsTr("Favori") : "☆ " + qsTr("Favori")
                        onClicked: editorController.toggleFavorite()
                    }

                    PanelBtn {
                        objectName: "popoutPlayerButton"
                        visible: editorController.isVideo
                        text: qsTr("Ayrı Pencere")
                        onClicked: view.openPopoutPlayer()
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: Theme.borderWidth
                    color: Theme.hairline
                }
            }

            Item {
                id: canvasViewport
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true

                Rectangle {
                    anchors.fill: parent
                    color: Theme.canvas
                }

                Loader {
                    id: mpvLoader
                    anchors.fill: parent
                    active: editorController.isVideo

                    sourceComponent: MpvItem {
                        id: mpvPlayer
                        anchors.fill: parent
                        hwdecDisabled: appCore.shouldDisableHwDecode
                        source: editorController.fileUrl
                        trimRangeActive: editorController.hasTrimRange
                        trimStartSec: editorController.trimStartMs / 1000.0
                        trimEndSec: editorController.trimEndMs / 1000.0
                        onDurationChanged: editorController.syncDurationMs(Math.round(duration * 1000))
                        onPositionChanged: editorController.setCurrentPlaybackMs(Math.round(position * 1000))
                    }
                }

                Item {
                    anchors.fill: parent
                    visible: editorController.isScreenshot
                    clip: true

                    Image {
                        id: screenshotImage
                        anchors.centerIn: parent
                        width: canvasViewport.width
                        height: canvasViewport.height
                        source: editorController.isScreenshot ? editorController.fileUrl : ""
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                        cache: false
                        asynchronous: true
                        transformOrigin: Item.Center
                        scale: view.imageZoom
                        transform: Translate {
                            x: view.imagePanX * canvasViewport.width
                            y: view.imagePanY * canvasViewport.height
                        }
                    }
                }

                HoverHandler {
                    id: canvasHover
                    onPointChanged: {
                        if (view.isFullscreen) {
                            fullscreenHudOverlay.reveal()
                        }
                    }
                }

                Rectangle {
                    id: fullscreenHudOverlay

                    property bool recentlyActive: true

                    function reveal() {
                        recentlyActive = true
                        fullscreenHudHideTimer.restart()
                    }

                    visible: view.isFullscreen && view.activeZoom > 1.01
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.topMargin: 16
                    anchors.rightMargin: 16
                    z: 10
                    implicitWidth: fsHudRow.implicitWidth + 16
                    implicitHeight: fsHudRow.implicitHeight + 12
                    radius: Theme.pillRadius
                    color: Qt.rgba(0.06, 0.06, 0.06, 0.86)
                    border.width: 1
                    border.color: Qt.rgba(1.0, 1.0, 1.0, 0.14)

                    Timer {
                        id: fullscreenHudHideTimer
                        interval: 2500
                        repeat: false
                        onTriggered: fullscreenHudOverlay.recentlyActive = false
                    }

                    Connections {
                        target: view
                        function onIsFullscreenChanged() {
                            if (view.isFullscreen) {
                                fullscreenHudOverlay.reveal()
                            }
                        }
                    }

                    RowLayout {
                        id: fsHudRow
                        anchors.centerIn: parent
                        spacing: 8

                        Text {
                            text: Math.round(view.activeZoom * 100) + "%"
                            font: appCore.monoFont(11, false, 0.0, true)
                            color: Theme.primary
                        }

                        PanelBtn {
                            implicitHeight: 28
                            leftPadding: 10
                            rightPadding: 10
                            text: qsTr("Yakınlaştırmayı Sıfırla")
                            onClicked: view.resetAllZoom()
                        }
                    }
                }

                FullscreenIconBtn {
                    id: canvasFullscreenBtn
                    objectName: "fullscreenToggleButton"
                    visible: !editorController.cropEnabled
                    activeFullscreen: view.isFullscreen
                    preferAboveTip: true
                    tipText: view.isFullscreen
                        ? qsTr("Tam Ekrandan Çık (F / Esc)")
                        : qsTr("Tam Ekran (F)")
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.rightMargin: 14
                    anchors.bottomMargin: 14
                    z: 10
                    opacity: view.isFullscreen
                        ? ((fullscreenHudOverlay.recentlyActive || canvasFullscreenBtn.hovered || !(view.player && view.player.playing)) ? 1.0 : 0.0)
                        : ((canvasHover.hovered || canvasFullscreenBtn.hovered) ? 0.96 : 0.65)
                    onClicked: view.toggleFullscreenRequested()

                    Behavior on opacity {
                        NumberAnimation { duration: 160 }
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton
                    property real lastX: 0
                    property real lastY: 0
                    property real pressX: 0
                    property real pressY: 0
                    property bool movedBeyondClick: false

                    cursorShape: {
                        if (pressed && view.activeZoom > 1.01)
                            return Qt.ClosedHandCursor
                        if (view.activeZoom > 1.01)
                            return Qt.OpenHandCursor
                        if (editorController.isVideo && !editorController.cropEnabled)
                            return Qt.PointingHandCursor
                        return Qt.ArrowCursor
                    }

                    onWheel: function(wheel) {
                        if (editorController.cropEnabled)
                            return
                        var notches = wheel.angleDelta.y / 120.0
                        if (Math.abs(notches) < 0.01)
                            return
                        var factor = Math.pow(1.18, notches)
                        var normX = wheel.x / Math.max(1, width)
                        var normY = wheel.y / Math.max(1, height)
                        if (editorController.isVideo && view.player) {
                            view.player.zoomAt(factor, normX, normY)
                        } else {
                            let oldZoom = view.imageZoom
                            let next = Math.max(1.0, Math.min(6.0, oldZoom * factor))
                            view.imageZoom = next
                            if (next <= 1.01) {
                                view.imageZoom = 1.0
                                view.imagePanX = 0.0
                                view.imagePanY = 0.0
                            } else {
                                let cx = normX - 0.5
                                let cy = normY - 0.5
                                let scaleRatio = next / oldZoom
                                let maxPan = Math.max(0.0, (next - 1.0) * 0.5)
                                view.imagePanX = Math.max(-maxPan, Math.min(maxPan, cx - (cx - view.imagePanX) * scaleRatio))
                                view.imagePanY = Math.max(-maxPan, Math.min(maxPan, cy - (cy - view.imagePanY) * scaleRatio))
                            }
                        }
                    }

                    onPressed: function(mouse) {
                        lastX = mouse.x
                        lastY = mouse.y
                        pressX = mouse.x
                        pressY = mouse.y
                        movedBeyondClick = false
                        if (view.textInputFocused)
                            view.forceActiveFocus()
                    }

                    onPositionChanged: function(mouse) {
                        var dx = 0
                        var dy = 0
                        var dist = 0
                        if (!pressed)
                            return
                        dist = Math.sqrt(Math.pow(mouse.x - pressX, 2) + Math.pow(mouse.y - pressY, 2))
                        if (dist > 6) {
                            movedBeyondClick = true
                        }
                        if (view.activeZoom <= 1.01)
                            return
                        dx = (mouse.x - lastX) / Math.max(1, width)
                        dy = (mouse.y - lastY) / Math.max(1, height)
                        lastX = mouse.x
                        lastY = mouse.y
                        if (editorController.isVideo && view.player) {
                            view.player.panBy(dx / view.activeZoom, dy / view.activeZoom)
                        } else {
                            let maxPan = Math.max(0.0, (view.imageZoom - 1.0) * 0.5)
                            view.imagePanX = Math.max(-maxPan, Math.min(maxPan, view.imagePanX + dx))
                            view.imagePanY = Math.max(-maxPan, Math.min(maxPan, view.imagePanY + dy))
                        }
                    }

                    onClicked: {
                        var willPlay = false
                        if (movedBeyondClick || !editorController.isVideo || !view.player || editorController.cropEnabled)
                            return
                        willPlay = !view.player.playing
                        view.player.togglePlayPause()
                        playFeedbackOverlay.trigger(willPlay)
                    }
                }

                Rectangle {
                    id: playFeedbackOverlay

                    property bool showPlayGlyph: true

                    function trigger(isPlayingNext) {
                        showPlayGlyph = isPlayingNext
                        playCueCanvas.requestPaint()
                        cueAnim.restart()
                    }

                    anchors.centerIn: parent
                    width: 64
                    height: 64
                    radius: 32
                    color: Qt.rgba(0.08, 0.08, 0.08, 0.84)
                    border.width: 1
                    border.color: Qt.rgba(1.0, 1.0, 1.0, 0.16)
                    opacity: 0.0
                    scale: 0.86
                    visible: opacity > 0.01
                    z: 8

                    ParallelAnimation {
                        id: cueAnim

                        SequentialAnimation {
                            NumberAnimation { target: playFeedbackOverlay; property: "scale"; from: 0.86; to: 1.0; duration: 110; easing.type: Easing.OutCubic }
                            NumberAnimation { target: playFeedbackOverlay; property: "scale"; to: 1.10; duration: 250; easing.type: Easing.OutCubic }
                        }

                        SequentialAnimation {
                            NumberAnimation { target: playFeedbackOverlay; property: "opacity"; from: 0.0; to: 0.96; duration: 75 }
                            PauseAnimation { duration: 115 }
                            NumberAnimation { target: playFeedbackOverlay; property: "opacity"; to: 0.0; duration: 170; easing.type: Easing.InCubic }
                        }
                    }

                    Canvas {
                        id: playCueCanvas
                        anchors.centerIn: parent
                        width: 26
                        height: 26
                        onPaint: {
                            var ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            ctx.fillStyle = "#FFFFFF"
                            if (playFeedbackOverlay.showPlayGlyph) {
                                ctx.beginPath()
                                ctx.moveTo(7.5, 4.5)
                                ctx.lineTo(22.0, 13.0)
                                ctx.lineTo(7.5, 21.5)
                                ctx.closePath()
                                ctx.fill()
                            } else {
                                ctx.fillRect(6.0, 5.0, 4.8, 16.0)
                                ctx.fillRect(15.2, 5.0, 4.8, 16.0)
                            }
                        }
                    }
                }

                EdgeNavBtn {
                    anchors.left: parent.left
                    anchors.leftMargin: 16
                    anchors.verticalCenter: parent.verticalCenter
                    z: 9
                    isNext: false
                    visible: !editorController.cropEnabled && editorController.hasPreviousMedia
                    opacity: (canvasHover.hovered || hovered) ? 1.0 : 0.34
                    tipText: qsTr("Önceki: %1").arg(editorController.previousMediaTitle)
                    onClicked: editorController.openPreviousMedia()

                    Behavior on opacity {
                        NumberAnimation { duration: Theme.animFast }
                    }
                }

                EdgeNavBtn {
                    anchors.right: parent.right
                    anchors.rightMargin: 16
                    anchors.verticalCenter: parent.verticalCenter
                    z: 9
                    isNext: true
                    visible: !editorController.cropEnabled && editorController.hasNextMedia
                    opacity: (canvasHover.hovered || hovered) ? 1.0 : 0.34
                    tipText: qsTr("Sonraki: %1").arg(editorController.nextMediaTitle)
                    onClicked: editorController.openNextMedia()

                    Behavior on opacity {
                        NumberAnimation { duration: Theme.animFast }
                    }
                }

                Item {
                    id: cropOverlay
                    visible: editorController.cropEnabled

                    readonly property real mediaW: editorController.width > 0 ? editorController.width : 1920
                    readonly property real mediaH: editorController.height > 0 ? editorController.height : 1080
                    readonly property real fitScale: Math.min(
                        Math.max(1, canvasViewport.width) / mediaW,
                        Math.max(1, canvasViewport.height) / mediaH)

                    width: Math.max(1, Math.round(mediaW * fitScale))
                    height: Math.max(1, Math.round(mediaH * fitScale))
                    x: Math.round((canvasViewport.width - width) / 2)
                    y: Math.round((canvasViewport.height - height) / 2)

                    readonly property real rx: editorController.cropX * width
                    readonly property real ry: editorController.cropY * height
                    readonly property real rw: editorController.cropW * width
                    readonly property real rh: editorController.cropH * height

                    Rectangle { x: 0; y: 0; width: parent.width; height: cropOverlay.ry; color: Qt.rgba(0, 0, 0, 0.58) }
                    Rectangle { x: 0; y: cropOverlay.ry + cropOverlay.rh; width: parent.width; height: Math.max(0, parent.height - cropOverlay.ry - cropOverlay.rh); color: Qt.rgba(0, 0, 0, 0.58) }
                    Rectangle { x: 0; y: cropOverlay.ry; width: cropOverlay.rx; height: cropOverlay.rh; color: Qt.rgba(0, 0, 0, 0.58) }
                    Rectangle { x: cropOverlay.rx + cropOverlay.rw; y: cropOverlay.ry; width: Math.max(0, parent.width - cropOverlay.rx - cropOverlay.rw); height: cropOverlay.rh; color: Qt.rgba(0, 0, 0, 0.58) }

                    Rectangle {
                        x: cropOverlay.rx
                        y: cropOverlay.ry
                        width: cropOverlay.rw
                        height: cropOverlay.rh
                        color: "transparent"
                        border.width: 2
                        border.color: Theme.primary

                        Rectangle { x: parent.width / 3; y: 0; width: 1; height: parent.height; color: Qt.rgba(1, 1, 1, 0.22) }
                        Rectangle { x: (parent.width * 2) / 3; y: 0; width: 1; height: parent.height; color: Qt.rgba(1, 1, 1, 0.22) }
                        Rectangle { x: 0; y: parent.height / 3; width: parent.width; height: 1; color: Qt.rgba(1, 1, 1, 0.22) }
                        Rectangle { x: 0; y: (parent.height * 2) / 3; width: parent.width; height: 1; color: Qt.rgba(1, 1, 1, 0.22) }

                        Rectangle {
                            x: 6
                            y: 6
                            visible: parent.width > 92 && parent.height > 36
                            implicitHeight: 20
                            implicitWidth: cropDimFloat.implicitWidth + 10
                            radius: 4
                            color: Qt.rgba(0, 0, 0, 0.78)

                            Text {
                                id: cropDimFloat
                                anchors.centerIn: parent
                                text: editorController.cropDimensionsText
                                font: appCore.monoFont(10, false, 0.0, true)
                                color: Theme.ink
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.SizeAllCursor
                            property real dragStartX: 0
                            property real dragStartY: 0
                            property real origX: 0
                            property real origY: 0

                            onPressed: function(mouse) {
                                dragStartX = mouse.x
                                dragStartY = mouse.y
                                origX = editorController.cropX
                                origY = editorController.cropY
                            }
                            onPositionChanged: function(mouse) {
                                var nx = 0
                                var ny = 0
                                if (!pressed || cropOverlay.width <= 0 || cropOverlay.height <= 0)
                                    return
                                nx = origX + (mouse.x - dragStartX) / cropOverlay.width
                                ny = origY + (mouse.y - dragStartY) / cropOverlay.height
                                nx = Math.max(0, Math.min(1.0 - editorController.cropW, nx))
                                ny = Math.max(0, Math.min(1.0 - editorController.cropH, ny))
                                editorController.setCropNormalized(nx, ny, editorController.cropW, editorController.cropH)
                            }
                        }

                        Rectangle {
                            width: 14
                            height: 14
                            radius: 7
                            x: -7
                            y: -7
                            color: Theme.primary
                            border.width: 2
                            border.color: Theme.ink

                            MouseArea {
                                anchors.fill: parent
                                anchors.margins: -4
                                cursorShape: Qt.SizeFDiagCursor
                                property real startX: 0
                                property real startY: 0
                                property real origX: 0
                                property real origY: 0
                                property real anchorR: 0
                                property real anchorB: 0

                                onPressed: function(mouse) {
                                    var pt = mapToItem(cropOverlay, mouse.x, mouse.y)
                                    startX = pt.x
                                    startY = pt.y
                                    origX = editorController.cropX
                                    origY = editorController.cropY
                                    anchorR = editorController.cropX + editorController.cropW
                                    anchorB = editorController.cropY + editorController.cropH
                                }
                                onPositionChanged: function(mouse) {
                                    var pt = Qt.point(0, 0)
                                    var nx = 0
                                    var ny = 0
                                    if (!pressed || cropOverlay.width <= 0 || cropOverlay.height <= 0)
                                        return
                                    pt = mapToItem(cropOverlay, mouse.x, mouse.y)
                                    nx = Math.max(0, Math.min(anchorR - 0.05, origX + (pt.x - startX) / cropOverlay.width))
                                    ny = Math.max(0, Math.min(anchorB - 0.05, origY + (pt.y - startY) / cropOverlay.height))
                                    view.activeCropPreset = "free"
                                    editorController.setCropNormalized(nx, ny, anchorR - nx, anchorB - ny)
                                }
                            }
                        }

                        Rectangle {
                            width: 14
                            height: 14
                            radius: 7
                            x: parent.width - 7
                            y: -7
                            color: Theme.primary
                            border.width: 2
                            border.color: Theme.ink

                            MouseArea {
                                anchors.fill: parent
                                anchors.margins: -4
                                cursorShape: Qt.SizeBDiagCursor
                                property real startX: 0
                                property real startY: 0
                                property real origW: 0
                                property real origY: 0
                                property real anchorB: 0

                                onPressed: function(mouse) {
                                    var pt = mapToItem(cropOverlay, mouse.x, mouse.y)
                                    startX = pt.x
                                    startY = pt.y
                                    origW = editorController.cropW
                                    origY = editorController.cropY
                                    anchorB = editorController.cropY + editorController.cropH
                                }
                                onPositionChanged: function(mouse) {
                                    var pt = Qt.point(0, 0)
                                    var nw = 0
                                    var ny = 0
                                    if (!pressed || cropOverlay.width <= 0 || cropOverlay.height <= 0)
                                        return
                                    pt = mapToItem(cropOverlay, mouse.x, mouse.y)
                                    nw = Math.max(0.05, Math.min(1.0 - editorController.cropX, origW + (pt.x - startX) / cropOverlay.width))
                                    ny = Math.max(0, Math.min(anchorB - 0.05, origY + (pt.y - startY) / cropOverlay.height))
                                    view.activeCropPreset = "free"
                                    editorController.setCropNormalized(editorController.cropX, ny, nw, anchorB - ny)
                                }
                            }
                        }

                        Rectangle {
                            width: 14
                            height: 14
                            radius: 7
                            x: -7
                            y: parent.height - 7
                            color: Theme.primary
                            border.width: 2
                            border.color: Theme.ink

                            MouseArea {
                                anchors.fill: parent
                                anchors.margins: -4
                                cursorShape: Qt.SizeBDiagCursor
                                property real startX: 0
                                property real startY: 0
                                property real origX: 0
                                property real anchorR: 0
                                property real origH: 0

                                onPressed: function(mouse) {
                                    var pt = mapToItem(cropOverlay, mouse.x, mouse.y)
                                    startX = pt.x
                                    startY = pt.y
                                    origX = editorController.cropX
                                    anchorR = editorController.cropX + editorController.cropW
                                    origH = editorController.cropH
                                }
                                onPositionChanged: function(mouse) {
                                    var pt = Qt.point(0, 0)
                                    var nx = 0
                                    var nh = 0
                                    if (!pressed || cropOverlay.width <= 0 || cropOverlay.height <= 0)
                                        return
                                    pt = mapToItem(cropOverlay, mouse.x, mouse.y)
                                    nx = Math.max(0, Math.min(anchorR - 0.05, origX + (pt.x - startX) / cropOverlay.width))
                                    nh = Math.max(0.05, Math.min(1.0 - editorController.cropY, origH + (pt.y - startY) / cropOverlay.height))
                                    view.activeCropPreset = "free"
                                    editorController.setCropNormalized(nx, editorController.cropY, anchorR - nx, nh)
                                }
                            }
                        }

                        Rectangle {
                            width: 14
                            height: 14
                            radius: 7
                            x: parent.width - 7
                            y: parent.height - 7
                            color: Theme.primary
                            border.width: 2
                            border.color: Theme.ink

                            MouseArea {
                                anchors.fill: parent
                                anchors.margins: -4
                                cursorShape: Qt.SizeFDiagCursor
                                property real startX: 0
                                property real startY: 0
                                property real origW: 0
                                property real origH: 0

                                onPressed: function(mouse) {
                                    var pt = mapToItem(cropOverlay, mouse.x, mouse.y)
                                    startX = pt.x
                                    startY = pt.y
                                    origW = editorController.cropW
                                    origH = editorController.cropH
                                }
                                onPositionChanged: function(mouse) {
                                    var pt = Qt.point(0, 0)
                                    var nw = 0
                                    var nh = 0
                                    if (!pressed || cropOverlay.width <= 0 || cropOverlay.height <= 0)
                                        return
                                    pt = mapToItem(cropOverlay, mouse.x, mouse.y)
                                    nw = Math.max(0.05, Math.min(1.0 - editorController.cropX, origW + (pt.x - startX) / cropOverlay.width))
                                    nh = Math.max(0.05, Math.min(1.0 - editorController.cropY, origH + (pt.y - startY) / cropOverlay.height))
                                    view.activeCropPreset = "free"
                                    editorController.setCropNormalized(editorController.cropX, editorController.cropY, nw, nh)
                                }
                            }
                        }
                    }
                }
            }

            Loader {
                Layout.fillWidth: true
                active: editorController.isVideo
                visible: active

                sourceComponent: Timeline {
                    positionSec: view.player ? view.player.position : 0
                    durationSec: view.player ? view.player.duration : (editorController.durationMs / 1000.0)
                    playing: view.player ? view.player.playing : false
                    bookmarks: editorController.bookmarks
                    trimStartSec: editorController.trimStartMs / 1000.0
                    trimEndSec: editorController.trimEndMs / 1000.0
                    hasTrimRange: editorController.hasTrimRange
                    volume: view.player ? view.player.volume : 100
                    muted: view.player ? view.player.muted : false
                    playbackSpeed: view.player ? view.player.playbackSpeed : 1.0

                    onTogglePlayPauseRequested: {
                        if (view.player) view.player.togglePlayPause()
                    }
                    onScrubStarted: {
                        if (view.player && view.player.playing) {
                            view.resumePlaybackAfterScrub = true
                            view.player.pause()
                        } else {
                            view.resumePlaybackAfterScrub = false
                        }
                    }
                    onScrubEnded: {
                        if (view.resumePlaybackAfterScrub) {
                            view.resumePlaybackAfterScrub = false
                            if (view.player) view.player.play()
                        }
                    }
                    onSeekRequested: function(sec) {
                        if (view.player) view.player.seek(sec)
                    }
                    onStepBackwardRequested: {
                        if (view.player) view.player.stepFrameBackward()
                    }
                    onStepForwardRequested: {
                        if (view.player) view.player.stepFrameForward()
                    }
                    onAddBookmarkRequested: function(sec) {
                        editorController.addBookmark(Math.round(sec * 1000))
                    }
                    onPrevBookmarkRequested: function(sec) {
                        var targetMs = editorController.prevBookmarkMs(Math.round(sec * 1000))
                        if (targetMs >= 0 && view.player) view.player.seek(targetMs / 1000.0)
                    }
                    onNextBookmarkRequested: function(sec) {
                        var targetMs = editorController.nextBookmarkMs(Math.round(sec * 1000))
                        if (targetMs >= 0 && view.player) view.player.seek(targetMs / 1000.0)
                    }
                    onSetTrimStartRequested: function(sec) {
                        editorController.setTrimStartMs(Math.round(sec * 1000))
                    }
                    onSetTrimEndRequested: function(sec) {
                        editorController.setTrimEndMs(Math.round(sec * 1000))
                    }
                    onSetTrimRangeRequested: function(startSec, endSec) {
                        editorController.setTrimRangeMs(Math.round(startSec * 1000), Math.round(endSec * 1000))
                    }
                    onResetTrimRequested: editorController.resetTrim()
                    onVolumeChangedRequested: function(vol) {
                        if (view.player) {
                            view.player.muted = false
                            view.player.volume = vol
                        }
                    }
                    onToggleMuteRequested: {
                        if (view.player) view.player.muted = !view.player.muted
                    }
                    onCycleSpeedRequested: view.cyclePlaybackSpeed()
                }
            }
        }

        Rectangle {
            visible: !view.isFullscreen
            Layout.preferredWidth: 316
            Layout.fillHeight: true
            color: Theme.surface

            Rectangle {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: Theme.borderWidth
                color: Theme.hairline
            }

            Flickable {
                id: inspectorFlick
                property bool sliderDragging: false

                anchors.fill: parent
                anchors.margins: 14
                clip: true
                interactive: false
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                pixelAligned: true
                maximumFlickVelocity: 4500
                flickDeceleration: 3200
                contentWidth: width
                contentHeight: inspectorCol.implicitHeight + 16
                ScrollBar.vertical: DarkScrollBar {}

                SmoothWheelHandler {
                    flickable: inspectorFlick
                    pixelsPerNotch: 150
                }

                ColumnLayout {
                    id: inspectorCol
                    width: parent.width
                    spacing: 14

                    Rectangle {
                        visible: editorController.isVideo
                        Layout.fillWidth: true
                        implicitHeight: mixerCol.implicitHeight + 28
                        radius: view.cardRadius
                        color: Theme.surfaceCard

                        ColumnLayout {
                            id: mixerCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 12

                            Text {
                                text: qsTr("Ses Kanalları")
                                font.family: Theme.fontSans
                                font.pixelSize: 15
                                font.weight: Font.Bold
                                color: Theme.ink
                            }

                            Text {
                                visible: !view.player || view.player.audioTracks.length === 0
                                text: qsTr("Dosyada ses izi bulunamadı.")
                                font.family: Theme.fontSans
                                font.pixelSize: 12
                                color: Theme.mute
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            Repeater {
                                model: view.player ? view.player.audioTracks : []

                                delegate: ColumnLayout {
                                    id: trackRow

                                    required property var modelData
                                    required property int index

                                    Layout.fillWidth: true
                                    spacing: 6

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8

                                        Text {
                                            Layout.fillWidth: true
                                            text: trackRow.modelData.title.length > 0
                                                ? trackRow.modelData.title
                                                : qsTr("Ses İzi %1").arg(trackRow.index + 1)
                                            font.family: Theme.fontSans
                                            font.pixelSize: 13
                                            font.weight: Font.Bold
                                            color: Theme.ink
                                            elide: Text.ElideRight
                                        }

                                        Rectangle {
                                            implicitHeight: 22
                                            implicitWidth: Math.max(54, trackGainText.implicitWidth + 12)
                                            radius: Theme.pillRadius
                                            color: trackGainResetMouse.containsMouse ? Theme.surfaceRaised : Theme.surfaceHover

                                            DarkToolTip {
                                                targetHovered: trackGainResetMouse.containsMouse
                                                preferAbove: true
                                                text: qsTr("0 dB'ye sıfırla")
                                            }

                                            Text {
                                                id: trackGainText
                                                readonly property int displayDb: Math.round(gainSlider.value)
                                                anchors.centerIn: parent
                                                text: (displayDb > 0 ? "+" : "") + (displayDb === 0 ? "0" : displayDb) + " dB"
                                                font: appCore.monoFont(11, false, 0.0, true)
                                                color: displayDb === 0 ? Theme.mute : Theme.primary
                                            }

                                            MouseArea {
                                                id: trackGainResetMouse
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: {
                                                    if (view.player) {
                                                        view.player.setTrackGainDb(trackRow.modelData.id, 0)
                                                    }
                                                }
                                            }
                                        }

                                        ToggleSwitch {
                                            checked: trackRow.modelData.enabled
                                            onToggled: function(val) {
                                                if (view.player) {
                                                    view.player.setTrackEnabled(trackRow.modelData.id, val)
                                                }
                                            }
                                        }
                                    }

                                    DarkSlider {
                                        id: gainSlider
                                        Layout.fillWidth: true
                                        from: -24.0
                                        to: 12.0
                                        stepSize: 0.0
                                        notchPosition: 24.0 / 36.0
                                        enabled: trackRow.modelData.enabled

                                        Binding {
                                            target: gainSlider
                                            property: "value"
                                            value: trackRow.modelData.gainDb
                                            when: !gainSlider.pressed
                                            restoreMode: Binding.RestoreNone
                                        }

                                        onMoved: {
                                            if (view.player) {
                                                if (pressed) {
                                                    view.player.previewTrackGainDb(trackRow.modelData.id, value)
                                                } else {
                                                    view.player.setTrackGainDb(trackRow.modelData.id, Math.round(value))
                                                }
                                            }
                                        }

                                        onPressedChanged: {
                                            inspectorFlick.sliderDragging = pressed
                                            if (!pressed && view.player) {
                                                view.player.setTrackGainDb(trackRow.modelData.id, Math.round(value))
                                            }
                                        }

                                        Component.onDestruction: {
                                            if (inspectorFlick.sliderDragging) {
                                                inspectorFlick.sliderDragging = false
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: cropCol.implicitHeight + 28
                        radius: view.cardRadius
                        color: Theme.surfaceCard

                        ColumnLayout {
                            id: cropCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 12

                            RowLayout {
                                Layout.fillWidth: true

                                Text {
                                    text: qsTr("Çerçeveyi Kırp")
                                    font.family: Theme.fontSans
                                    font.pixelSize: 15
                                    font.weight: Font.Bold
                                    color: Theme.ink
                                }

                                Item { Layout.fillWidth: true }

                                Text {
                                    text: editorController.cropDimensionsText
                                    font: appCore.monoFont(11)
                                    color: Theme.mute
                                }
                            }

                            Flow {
                                Layout.fillWidth: true
                                spacing: 6

                                PanelBtn {
                                    text: qsTr("Serbest")
                                    active: editorController.cropEnabled && (view.activeCropPreset === "" || view.activeCropPreset === "free")
                                    onClicked: {
                                        view.activeCropPreset = "free"
                                        if (!editorController.cropEnabled) {
                                            editorController.setCropNormalized(0.1, 0.1, 0.8, 0.8)
                                        }
                                    }
                                }
                                PanelBtn {
                                    text: "16:9"
                                    active: editorController.cropEnabled && view.activeCropPreset === "16:9"
                                    onClicked: {
                                        view.activeCropPreset = "16:9"
                                        editorController.applyAspectCrop(16.0 / 9.0)
                                    }
                                }
                                PanelBtn {
                                    text: "9:16"
                                    active: editorController.cropEnabled && view.activeCropPreset === "9:16"
                                    onClicked: {
                                        view.activeCropPreset = "9:16"
                                        editorController.applyAspectCrop(9.0 / 16.0)
                                    }
                                }
                                PanelBtn {
                                    text: "1:1"
                                    active: editorController.cropEnabled && view.activeCropPreset === "1:1"
                                    onClicked: {
                                        view.activeCropPreset = "1:1"
                                        editorController.applyAspectCrop(1.0)
                                    }
                                }
                                PanelBtn {
                                    text: qsTr("Sıfırla")
                                    enabled: editorController.cropEnabled
                                    onClicked: {
                                        view.activeCropPreset = ""
                                        editorController.resetCrop()
                                    }
                                }
                            }
                        }
                    }

                    Rectangle {
                        visible: editorController.isScreenshot
                        Layout.fillWidth: true
                        implicitHeight: resizeCol.implicitHeight + 28
                        radius: view.cardRadius
                        color: Theme.surfaceCard

                        ColumnLayout {
                            id: resizeCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 12

                            Text {
                                text: qsTr("Boyutlandır ve Kaydet")
                                font.family: Theme.fontSans
                                font.pixelSize: 15
                                font.weight: Font.Bold
                                color: Theme.ink
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                NumberField {
                                    id: widthInput
                                    modelValue: view.resizeWidth
                                    Layout.fillWidth: true
                                    implicitHeight: 34
                                    validator: IntValidator { bottom: 16; top: 15360 }
                                    onTextEdited: {
                                        var w = parseInt(text)
                                        if (w >= 16) {
                                            if (view.lockAspect) {
                                                view.resizeHeight = Math.max(16, Math.round(w / view.resizeAspect))
                                            }
                                            view.resizeWidth = w
                                        }
                                    }
                                }

                                Text {
                                    text: "×"
                                    font: appCore.monoFont(12)
                                    color: Theme.mute
                                }

                                NumberField {
                                    id: heightInput
                                    modelValue: view.resizeHeight
                                    Layout.fillWidth: true
                                    implicitHeight: 34
                                    validator: IntValidator { bottom: 16; top: 8640 }
                                    onTextEdited: {
                                        var h = parseInt(text)
                                        if (h >= 16) {
                                            if (view.lockAspect) {
                                                view.resizeWidth = Math.max(16, Math.round(h * view.resizeAspect))
                                            }
                                            view.resizeHeight = h
                                        }
                                    }
                                }
                            }

                            Flow {
                                Layout.fillWidth: true
                                spacing: 6

                                PanelBtn {
                                    text: qsTr("%%1").arg(75)
                                    onClicked: view.scaleResizeFromCrop(0.75)
                                }
                                PanelBtn {
                                    text: qsTr("%%1").arg(50)
                                    onClicked: view.scaleResizeFromCrop(0.50)
                                }
                                PanelBtn {
                                    text: qsTr("Orijinal")
                                    onClicked: view.syncResizeFromCrop()
                                }
                                PanelBtn {
                                    text: view.lockAspect ? qsTr("Oran Kilidi: Açık") : qsTr("Oran Kilidi: Kapalı")
                                    active: view.lockAspect
                                    onClicked: {
                                        if (!view.lockAspect && view.resizeHeight > 0)
                                            view.resizeAspect = view.resizeWidth / view.resizeHeight
                                        view.lockAspect = !view.lockAspect
                                    }
                                }
                            }

                            PrimaryActionBtn {
                                Layout.fillWidth: true
                                text: qsTr("Kopya Olarak Kaydet")
                                onClicked: {
                                    var saved = editorController.saveEditedScreenshot(view.resizeWidth, view.resizeHeight, false)
                                    if (saved.length > 0) {
                                        view.savedNotice = qsTr("Düzenlenen kopya kaydedildi.")
                                    }
                                }
                            }

                            Text {
                                visible: view.savedNotice.length > 0
                                text: view.savedNotice
                                font.family: Theme.fontSans
                                font.pixelSize: 12
                                color: Theme.primary
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }
                    }

                    Rectangle {
                        id: exportCard
                        visible: editorController.isVideo
                        Layout.fillWidth: true
                        implicitHeight: exportCol.implicitHeight + 28
                        radius: view.cardRadius
                        color: Theme.surfaceCard

                        readonly property real activePlaybackSpeed: view.player ? view.player.playbackSpeed : 1.0
                        readonly property real activeAudioVolume: view.player ? view.player.volume : 100.0
                        readonly property bool activeAudioMuted: view.player ? view.player.muted : false
                        readonly property bool hasSpeedAdjust: Math.abs(activePlaybackSpeed - 1.0) >= 0.01
                        readonly property bool hasAudioAdjust: view.exportMode !== "animated"
                            && (activeAudioMuted || Math.abs(activeAudioVolume - 100.0) >= 1)
                        readonly property double effectiveDurationSec: Math.max(
                            0.25,
                            (editorController.trimmedDurationMs / 1000.0) / Math.max(0.25, activePlaybackSpeed))

                        readonly property var sizePlan: view.exportMode === "target_size"
                            ? exportQueue.previewTargetSizePlan(view.exportTargetMb, effectiveDurationSec, activeAudioMuted)
                            : ({ summaryText: "", smartDownscaled: false })

                        ColumnLayout {
                            id: exportCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 12

                            RowLayout {
                                Layout.fillWidth: true

                                Text {
                                    text: qsTr("Dışa Aktar")
                                    font.family: Theme.fontSans
                                    font.pixelSize: 15
                                    font.weight: Font.Bold
                                    color: Theme.ink
                                }

                                Item { Layout.fillWidth: true }

                                Text {
                                    text: editorController.formattedTrimRange
                                    font: appCore.monoFont(11)
                                    color: editorController.hasTrimRange ? Theme.primary : Theme.mute
                                }
                            }

                            Flow {
                                Layout.fillWidth: true
                                spacing: 6

                                PanelBtn {
                                    text: qsTr("Kayıpsız Kırp")
                                    active: view.exportMode === "lossless"
                                    onClicked: view.exportMode = "lossless"
                                }
                                PanelBtn {
                                    text: qsTr("Hedef Boyut")
                                    active: view.exportMode === "target_size"
                                    onClicked: view.exportMode = "target_size"
                                }
                                PanelBtn {
                                    text: qsTr("WebP / GIF")
                                    active: view.exportMode === "animated"
                                    onClicked: view.exportMode = "animated"
                                }
                            }

                            Rectangle {
                                visible: exportCard.hasSpeedAdjust || exportCard.hasAudioAdjust
                                Layout.fillWidth: true
                                implicitHeight: activeAdjText.implicitHeight + 12
                                radius: view.controlRadius
                                color: Theme.primarySubtle
                                border.width: Theme.borderWidth
                                border.color: Qt.rgba(0.118, 0.843, 0.376, 0.28)

                                Text {
                                    id: activeAdjText
                                    anchors.fill: parent
                                    anchors.margins: 6
                                    readonly property string speedSummary: exportCard.hasSpeedAdjust
                                        ? (qsTr("Hız: %1x").arg(exportCard.activePlaybackSpeed.toFixed(2).replace(/\.?0+$/, "")))
                                        : ""
                                    readonly property string audioSummary: exportCard.hasAudioAdjust && (exportCard.activeAudioMuted || exportCard.activeAudioVolume <= 0.5)
                                        ? qsTr("Ses: Sessiz")
                                        : (exportCard.hasAudioAdjust
                                            ? qsTr("Ses: %1%").arg(Math.round(exportCard.activeAudioVolume))
                                            : "")
                                    text: {
                                        var parts = []
                                        if (speedSummary.length > 0) parts.push(speedSummary)
                                        if (audioSummary.length > 0) parts.push(audioSummary)
                                        return qsTr("Çıktıya uygulanacak: %1").arg(parts.join("  ·  "))
                                    }
                                    font: appCore.monoFont(11)
                                    color: Theme.primary
                                    wrapMode: Text.WordWrap
                                }
                            }

                            Text {
                                visible: view.exportMode === "lossless"
                                text: (exportCard.hasSpeedAdjust || exportCard.hasAudioAdjust)
                                    ? qsTr("Seçili aralığı oynatma hızı ve ses düzeyi ayarlarıyla dışa aktarır.")
                                    : qsTr("Seçili aralığı yeniden kodlamadan orijinal kalitesinde kaydeder.")
                                font.family: Theme.fontSans
                                font.pixelSize: 12
                                color: Theme.mute
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            Text {
                                visible: view.exportMode === "lossless" && editorController.cropEnabled
                                text: qsTr("Çerçeve kırpma bu modda uygulanmaz; kırpılmış video için Hedef Boyut veya WebP / GIF seçin.")
                                font.family: Theme.fontSans
                                font.pixelSize: 12
                                color: Theme.statusWarning
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            ColumnLayout {
                                visible: view.exportMode === "target_size"
                                Layout.fillWidth: true
                                spacing: 8

                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 6

                                    PanelBtn {
                                        text: "10 MB"
                                        active: view.exportTargetMb === 10
                                        onClicked: view.exportTargetMb = 10
                                    }
                                    PanelBtn {
                                        text: "20 MB"
                                        active: view.exportTargetMb === 20
                                        onClicked: view.exportTargetMb = 20
                                    }
                                    PanelBtn {
                                        text: "50 MB"
                                        active: view.exportTargetMb === 50
                                        onClicked: view.exportTargetMb = 50
                                    }
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Text {
                                        text: qsTr("Özel boyut:")
                                        font.family: Theme.fontSans
                                        font.pixelSize: 12
                                        color: Theme.mute
                                    }

                                    NumberField {
                                        id: customMbInput
                                        modelValue: view.exportTargetMb
                                        Layout.preferredWidth: 64
                                        implicitHeight: 30
                                        validator: IntValidator { bottom: 1; top: 4096 }
                                        font: appCore.monoFont(11)
                                        horizontalAlignment: TextInput.AlignHCenter
                                        leftPadding: 6
                                        rightPadding: 6
                                        onTextEdited: {
                                            var mb = parseInt(text)
                                            if (mb >= 1 && mb <= 4096) {
                                                view.exportTargetMb = mb
                                            }
                                        }
                                    }

                                    Text {
                                        text: "MB"
                                        font: appCore.monoFont(11)
                                        color: Theme.mute
                                    }

                                    Item {
                                        Layout.fillWidth: true
                                    }
                                }

                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 6

                                    PanelBtn {
                                        text: qsTr("CPU x264 (2 Geçiş)")
                                        active: !view.exportGpuFast || !appCore.hasHardwareEncoder
                                        onClicked: appCore.setExportUseGpuFast(false)
                                    }
                                    PanelBtn {
                                        visible: appCore.hasHardwareEncoder
                                        text: qsTr("Hızlı GPU (%1)").arg(appCore.primaryGpuEncoderLabel)
                                        active: view.exportGpuFast && appCore.hasHardwareEncoder
                                        onClicked: appCore.setExportUseGpuFast(true)
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    implicitHeight: planText.implicitHeight + 14
                                    radius: view.controlRadius
                                    color: Theme.surfaceElevated

                                    Text {
                                        id: planText
                                        anchors.fill: parent
                                        anchors.margins: 7
                                        text: exportCard.sizePlan.summaryText || ""
                                        font: appCore.monoFont(11)
                                        color: exportCard.sizePlan.smartDownscaled ? Theme.statusWarning : Theme.body
                                        wrapMode: Text.WordWrap
                                    }
                                }
                            }

                            ColumnLayout {
                                visible: view.exportMode === "animated"
                                Layout.fillWidth: true
                                spacing: 8

                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 6

                                    PanelBtn {
                                        text: "WebP"
                                        active: view.animatedFormat === "webp"
                                        onClicked: view.animatedFormat = "webp"
                                    }
                                    PanelBtn {
                                        text: "GIF"
                                        active: view.animatedFormat === "gif"
                                        onClicked: view.animatedFormat = "gif"
                                    }
                                    PanelBtn {
                                        text: "15 FPS"
                                        active: view.animatedFps === 15
                                        onClicked: view.animatedFps = 15
                                    }
                                    PanelBtn {
                                        text: "24 FPS"
                                        active: view.animatedFps === 24
                                        onClicked: view.animatedFps = 24
                                    }
                                }
                            }

                            PrimaryActionBtn {
                                Layout.fillWidth: true
                                enabled: !exportQueue.busy && editorController.mediaId > 0
                                text: exportQueue.busy ? qsTr("Dışa Aktarılıyor...") : qsTr("Dışa Aktar")
                                onClicked: {
                                    var sMs = 0
                                    var eMs = 0
                                    var cropRect = Qt.rect(0, 0, 0, 0)
                                    var jobId = 0
                                    sMs = editorController.hasTrimRange ? editorController.trimStartMs : 0
                                    eMs = editorController.hasTrimRange ? editorController.trimEndMs : editorController.durationMs
                                    cropRect = editorController.cropEnabled ? editorController.cropPixelRect : Qt.rect(0, 0, 0, 0)
                                    view.exportNotice = ""
                                    view.exportError = ""
                                    if (view.exportMode === "lossless") {
                                        jobId = exportQueue.enqueueLosslessTrim(
                                            editorController.mediaId,
                                            sMs,
                                            eMs,
                                            "",
                                            exportCard.activePlaybackSpeed,
                                            exportCard.activeAudioVolume,
                                            exportCard.activeAudioMuted,
                                            view.exportGpuFast)
                                    } else if (view.exportMode === "target_size") {
                                        jobId = exportQueue.enqueueTargetSizeExport(
                                            editorController.mediaId,
                                            sMs,
                                            eMs,
                                            view.exportTargetMb,
                                            view.exportGpuFast,
                                            cropRect,
                                            "",
                                            exportCard.activePlaybackSpeed,
                                            exportCard.activeAudioVolume,
                                            exportCard.activeAudioMuted)
                                    } else {
                                        jobId = exportQueue.enqueueAnimatedExport(
                                            editorController.mediaId,
                                            sMs,
                                            eMs,
                                            view.animatedFormat,
                                            960,
                                            view.animatedFps,
                                            cropRect,
                                            "",
                                            exportCard.activePlaybackSpeed)
                                    }
                                    if (jobId > 0) {
                                        view.exportNotice = qsTr("Dışa aktarma kuyruğa eklendi.")
                                    }
                                }
                            }

                            ColumnLayout {
                                visible: exportQueue.busy
                                Layout.fillWidth: true
                                spacing: 6

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Text {
                                        Layout.fillWidth: true
                                        text: exportQueue.currentJobTitle
                                        font.family: Theme.fontSans
                                        font.pixelSize: 11
                                        color: Theme.mute
                                        elide: Text.ElideRight
                                    }

                                    Text {
                                        text: Math.round(exportQueue.currentProgress * 100) + "%"
                                        font: appCore.monoFont(11)
                                        color: Theme.ink
                                    }

                                    PanelBtn {
                                        text: qsTr("İptal")
                                        onClicked: exportQueue.cancelActiveJob()
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 5
                                    radius: 2.5
                                    color: Theme.hairlineStrong

                                    Rectangle {
                                        width: parent.width * Math.max(0.02, Math.min(1.0, exportQueue.currentProgress))
                                        height: parent.height
                                        radius: 2.5
                                        color: Theme.primary
                                    }
                                }
                            }

                            Text {
                                visible: view.exportError.length > 0
                                text: view.exportError
                                font.family: Theme.fontSans
                                font.pixelSize: 12
                                color: Theme.statusDanger
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            ColumnLayout {
                                visible: !exportQueue.busy && (exportQueue.lastOutputPath.length > 0 || view.exportNotice.length > 0)
                                Layout.fillWidth: true
                                spacing: 8

                                Text {
                                    text: exportQueue.lastOutputPath.length > 0
                                        ? qsTr("Kaydedildi: %1").arg(exportQueue.lastOutputPath.replace(/\\/g, "/").split("/").pop())
                                        : view.exportNotice
                                    font.family: Theme.fontSans
                                    font.pixelSize: 12
                                    color: Theme.statusReady
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }

                                RowLayout {
                                    visible: exportQueue.lastOutputPath.length > 0
                                    Layout.fillWidth: true
                                    spacing: 6

                                    PanelBtn {
                                        text: qsTr("Klasör")
                                        onClicked: libraryModel.revealInFolder(exportQueue.lastOutputPath)
                                    }

                                    PanelBtn {
                                        text: qsTr("Kopyala")
                                        onClicked: libraryModel.copyFileToClipboard(exportQueue.lastOutputPath, "clip")
                                    }
                                }
                            }
                        }
                    }

                    Rectangle {
                        visible: editorController.isVideo
                        Layout.fillWidth: true
                        implicitHeight: bmCol.implicitHeight + 28
                        radius: view.cardRadius
                        color: Theme.surfaceCard

                        ColumnLayout {
                            id: bmCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 10

                            Text {
                                text: qsTr("Yer İmleri (%1)").arg(editorController.bookmarks.length)
                                font.family: Theme.fontSans
                                font.pixelSize: 15
                                font.weight: Font.Bold
                                color: Theme.ink
                            }

                            Text {
                                visible: editorController.bookmarks.length === 0
                                text: qsTr("Önemli anlara atlamak için zaman çizelgesinden yer imi ekleyin.")
                                font.family: Theme.fontSans
                                font.pixelSize: 12
                                color: Theme.mute
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            Repeater {
                                model: editorController.bookmarks

                                delegate: Rectangle {
                                    id: bmItem

                                    required property var modelData

                                    Layout.fillWidth: true
                                    implicitHeight: 36
                                    radius: Theme.pillRadius
                                    color: Theme.surfaceHover

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 14
                                        anchors.rightMargin: 12
                                        spacing: 8

                                        Rectangle {
                                            Layout.preferredWidth: 8
                                            Layout.preferredHeight: 8
                                            radius: 4
                                            color: Theme.statusWarning
                                        }

                                        Text {
                                            text: bmItem.modelData.formattedTime
                                            font: appCore.monoFont(12, false, 0.0, true)
                                            color: Theme.ink
                                            Layout.fillWidth: true
                                        }

                                        MouseArea {
                                            Layout.fillHeight: true
                                            Layout.preferredWidth: 22
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: editorController.removeBookmark(bmItem.modelData.id)

                                            Text {
                                                anchors.centerIn: parent
                                                text: "×"
                                                font.pixelSize: 15
                                                color: Theme.mute
                                            }
                                        }
                                    }

                                    MouseArea {
                                        anchors.left: parent.left
                                        anchors.top: parent.top
                                        anchors.bottom: parent.bottom
                                        anchors.right: parent.right
                                        anchors.rightMargin: 32
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            if (view.player) {
                                                view.player.seek(bmItem.modelData.timestampMs / 1000.0)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Loader {
        id: popoutLoader
        active: view.popoutActive && editorController.isVideo

        sourceComponent: Window {
            id: popoutWin

            objectName: "popoutPlayerWindow"
            width: 960
            height: 580
            minimumWidth: 540
            minimumHeight: 360
            visible: true
            color: Theme.canvas
            title: "ClipStudio — " + view.popoutTitle

            property bool _initialSyncApplied: false
            property int _preFsVisibility: Window.Windowed
            readonly property bool isPopoutFullscreen: popoutWin.visibility === Window.FullScreen

            function togglePopoutFullscreen() {
                if (popoutWin.isPopoutFullscreen) {
                    if (popoutWin._preFsVisibility === Window.Maximized) {
                        popoutWin.showMaximized()
                    } else {
                        popoutWin.showNormal()
                    }
                } else {
                    popoutWin._preFsVisibility = (popoutWin.visibility === Window.Maximized)
                        ? Window.Maximized
                        : Window.Windowed
                    popoutWin.showFullScreen()
                }
            }

            function cyclePopoutSpeed() {
                var steps = [1.0, 0.5, 0.25, 1.5, 2.0]
                var nextIdx = 0
                for (let i = 0; i < steps.length; ++i) {
                    if (Math.abs(steps[i] - popoutMpv.playbackSpeed) < 0.05) {
                        nextIdx = (i + 1) % steps.length
                        break
                    }
                }
                popoutMpv.playbackSpeed = steps[nextIdx]
            }

            Component.onCompleted: {
                popoutWin.raise()
                popoutWin.requestActivate()
            }

            onClosing: function(close) {
                popoutMpv.stop()
                view.popoutActive = false
                close.accepted = true
            }

            Shortcut {
                sequences: ["Space"]
                context: Qt.WindowShortcut
                onActivated: popoutMpv.togglePlayPause()
            }
            Shortcut {
                sequences: ["F"]
                context: Qt.WindowShortcut
                onActivated: popoutWin.togglePopoutFullscreen()
            }
            Shortcut {
                sequences: ["M"]
                context: Qt.WindowShortcut
                onActivated: popoutMpv.muted = !popoutMpv.muted
            }
            Shortcut {
                sequences: ["Left", ","]
                context: Qt.WindowShortcut
                onActivated: popoutMpv.stepFrameBackward()
            }
            Shortcut {
                sequences: ["Right", "."]
                context: Qt.WindowShortcut
                onActivated: popoutMpv.stepFrameForward()
            }
            Shortcut {
                sequences: ["0"]
                context: Qt.WindowShortcut
                onActivated: popoutMpv.resetZoomPan()
            }
            Shortcut {
                sequences: ["Escape"]
                context: Qt.WindowShortcut
                onActivated: {
                    if (popoutWin.isPopoutFullscreen) {
                        popoutWin.togglePopoutFullscreen()
                    } else {
                        popoutWin.close()
                    }
                }
            }

            ColumnLayout {
                anchors.fill: parent
                spacing: 0

                Item {
                    id: popoutCanvas
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true

                    MpvItem {
                        id: popoutMpv
                        anchors.fill: parent
                        hwdecDisabled: appCore.shouldDisableHwDecode
                        source: view.popoutUrl
                        trimRangeActive: editorController.hasTrimRange
                        trimStartSec: editorController.trimStartMs / 1000.0
                        trimEndSec: editorController.trimEndMs / 1000.0

                        onLoadedChanged: {
                            if (loaded && !popoutWin._initialSyncApplied) {
                                popoutWin._initialSyncApplied = true
                                playbackSpeed = view.popoutInitialSpeed
                                volume = view.popoutInitialVol
                                muted = view.popoutInitialMuted
                                if (view.popoutInitialPos > 0.1) {
                                    seek(view.popoutInitialPos)
                                }
                                play()
                            }
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton
                        property real lastX: 0
                        property real lastY: 0
                        property real pressX: 0
                        property real pressY: 0
                        property bool movedBeyondClick: false

                        cursorShape: {
                            if (pressed && popoutMpv.zoomLevel > 1.01)
                                return Qt.ClosedHandCursor
                            if (popoutMpv.zoomLevel > 1.01)
                                return Qt.OpenHandCursor
                            return Qt.PointingHandCursor
                        }

                        onWheel: function(wheel) {
                            var notches = wheel.angleDelta.y / 120.0
                            if (Math.abs(notches) < 0.01)
                                return
                            var factor = Math.pow(1.18, notches)
                            popoutMpv.zoomAt(factor, wheel.x / Math.max(1, width), wheel.y / Math.max(1, height))
                        }

                        onPressed: function(mouse) {
                            lastX = mouse.x
                            lastY = mouse.y
                            pressX = mouse.x
                            pressY = mouse.y
                            movedBeyondClick = false
                        }

                        onPositionChanged: function(mouse) {
                            var dist = 0
                            var dx = 0
                            var dy = 0
                            if (!pressed)
                                return
                            dist = Math.sqrt(Math.pow(mouse.x - pressX, 2) + Math.pow(mouse.y - pressY, 2))
                            if (dist > 6) {
                                movedBeyondClick = true
                            }
                            if (popoutMpv.zoomLevel <= 1.01)
                                return
                            dx = (mouse.x - lastX) / Math.max(1, width)
                            dy = (mouse.y - lastY) / Math.max(1, height)
                            lastX = mouse.x
                            lastY = mouse.y
                            popoutMpv.panBy(dx / popoutMpv.zoomLevel, dy / popoutMpv.zoomLevel)
                        }

                        onClicked: {
                            if (!movedBeyondClick) {
                                popoutMpv.togglePlayPause()
                            }
                        }
                    }

                    Rectangle {
                        visible: popoutMpv.zoomLevel > 1.01
                        anchors.top: parent.top
                        anchors.right: parent.right
                        anchors.topMargin: 12
                        anchors.rightMargin: 12
                        implicitWidth: popZoomText.implicitWidth + 16
                        implicitHeight: 26
                        radius: Theme.pillRadius
                        color: Qt.rgba(0.06, 0.06, 0.06, 0.84)
                        border.width: 1
                        border.color: Qt.rgba(1.0, 1.0, 1.0, 0.14)

                        Text {
                            id: popZoomText
                            anchors.centerIn: parent
                            text: Math.round(popoutMpv.zoomLevel * 100) + "%"
                            font: appCore.monoFont(11, false, 0.0, true)
                            color: Theme.primary
                        }
                    }

                    FullscreenIconBtn {
                        activeFullscreen: popoutWin.isPopoutFullscreen
                        preferAboveTip: true
                        tipText: popoutWin.isPopoutFullscreen
                            ? qsTr("Tam Ekrandan Çık (F / Esc)")
                            : qsTr("Tam Ekran (F)")
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.rightMargin: 14
                        anchors.bottomMargin: 14
                        z: 10
                        opacity: hovered ? 0.96 : 0.72
                        onClicked: popoutWin.togglePopoutFullscreen()

                        Behavior on opacity {
                            NumberAnimation { duration: 160 }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: popControlsCol.implicitHeight + 16
                    color: Theme.surface

                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        height: Theme.borderWidth
                        color: Theme.hairline
                    }

                    ColumnLayout {
                        id: popControlsCol
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 14
                        anchors.topMargin: 8
                        anchors.bottomMargin: 8
                        spacing: 6

                        Item {
                            id: popSeekTrack
                            Layout.fillWidth: true
                            implicitHeight: 16

                            readonly property real dur: popoutMpv.duration > 0 ? popoutMpv.duration : 1.0
                            readonly property real ratio: Math.max(0, Math.min(1, popoutMpv.position / dur))
                            readonly property real trimStartR: Math.max(0, Math.min(1, (editorController.trimStartMs / 1000.0) / dur))
                            readonly property real trimEndR: Math.max(trimStartR, Math.min(1, (editorController.trimEndMs / 1000.0) / dur))

                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width
                                height: 5
                                radius: 2.5
                                color: Theme.surfaceElevated

                                Rectangle {
                                    visible: editorController.hasTrimRange
                                    x: parent.width * popSeekTrack.trimStartR
                                    width: Math.max(4, parent.width * (popSeekTrack.trimEndR - popSeekTrack.trimStartR))
                                    height: parent.height
                                    radius: 2.5
                                    color: Qt.rgba(0.118, 0.843, 0.376, 0.35)
                                }

                                Rectangle {
                                    width: parent.width * popSeekTrack.ratio
                                    height: parent.height
                                    radius: 2.5
                                    color: Theme.primary
                                }
                            }

                            Rectangle {
                                width: 12
                                height: 12
                                radius: 6
                                anchors.verticalCenter: parent.verticalCenter
                                x: Math.max(0, Math.min(parent.width - width, parent.width * popSeekTrack.ratio - width * 0.5))
                                color: Theme.ink
                                border.width: 2
                                border.color: Theme.primary
                            }

                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.LeftButton
                                cursorShape: Qt.PointingHandCursor
                                property bool resumeAfterScrub: false
                                onPressed: function(mouse) {
                                    if (popoutMpv.playing) {
                                        resumeAfterScrub = true
                                        popoutMpv.pause()
                                    } else {
                                        resumeAfterScrub = false
                                    }
                                    popoutMpv.seek((Math.max(0, Math.min(1, mouse.x / Math.max(1, width)))) * popSeekTrack.dur)
                                }
                                onPositionChanged: function(mouse) {
                                    if (pressed) {
                                        popoutMpv.seek((Math.max(0, Math.min(1, mouse.x / Math.max(1, width)))) * popSeekTrack.dur)
                                    }
                                }
                                onReleased: function(mouse) {
                                    popoutMpv.seek((Math.max(0, Math.min(1, mouse.x / Math.max(1, width)))) * popSeekTrack.dur)
                                    if (resumeAfterScrub) {
                                        resumeAfterScrub = false
                                        popoutMpv.play()
                                    }
                                }
                                onCanceled: {
                                    if (resumeAfterScrub) {
                                        resumeAfterScrub = false
                                        popoutMpv.play()
                                    }
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            PanelBtn {
                                id: popPlayPauseBtn
                                active: true
                                text: popoutMpv.playing ? qsTr("Duraklat") : qsTr("Oynat")
                                onClicked: popoutMpv.togglePlayPause()

                                contentItem: RowLayout {
                                    id: popPlayContent
                                    spacing: 6

                                    readonly property color iconTint: !popPlayPauseBtn.enabled
                                        ? Theme.faint
                                        : (popPlayPauseBtn.active ? Theme.textOnPrimary : Theme.ink)

                                    Item {
                                        Layout.preferredWidth: 10
                                        Layout.preferredHeight: 11
                                        Layout.alignment: Qt.AlignVCenter

                                        Row {
                                            anchors.centerIn: parent
                                            spacing: 2.5
                                            visible: popoutMpv.playing

                                            Rectangle {
                                                width: 3
                                                height: 10
                                                radius: 1
                                                color: popPlayContent.iconTint
                                            }

                                            Rectangle {
                                                width: 3
                                                height: 10
                                                radius: 1
                                                color: popPlayContent.iconTint
                                            }
                                        }

                                        Canvas {
                                            anchors.fill: parent
                                            visible: !popoutMpv.playing
                                            property color glyphColor: popPlayContent.iconTint
                                            onGlyphColorChanged: if (visible) requestPaint()
                                            onVisibleChanged: if (visible) requestPaint()
                                            onPaint: {
                                                var ctx = getContext("2d")
                                                ctx.clearRect(0, 0, width, height)
                                                ctx.fillStyle = String(glyphColor)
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
                                        text: popPlayPauseBtn.text
                                        font.family: Theme.fontSans
                                        font.pixelSize: 11
                                        font.weight: Font.Bold
                                        color: popPlayContent.iconTint
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                        Layout.alignment: Qt.AlignVCenter
                                    }
                                }
                            }

                            Text {
                                text: Theme.formatTimecode(popoutMpv.position) + " / " + Theme.formatTimecode(popoutMpv.duration)
                                font: appCore.monoFont(11, false, 0.0, true)
                                color: Theme.body
                            }

                            Item { Layout.fillWidth: true }

                            PanelBtn {
                                text: (Math.abs(popoutMpv.playbackSpeed - 1.0) < 0.01 ? "1x" : popoutMpv.playbackSpeed.toFixed(2).replace(/0$/, "") + "x")
                                active: Math.abs(popoutMpv.playbackSpeed - 1.0) >= 0.01
                                onClicked: popoutWin.cyclePopoutSpeed()
                            }

                            PanelBtn {
                                text: popoutMpv.muted || popoutMpv.volume <= 0 ? qsTr("Sessiz") : qsTr("Ses")
                                active: popoutMpv.muted
                                onClicked: popoutMpv.muted = !popoutMpv.muted
                            }

                            DarkSlider {
                                id: popVolSlider
                                Layout.preferredWidth: 82
                                handleDiameter: 12
                                from: 0
                                to: 100
                                stepSize: 1
                                fillColor: popoutMpv.muted ? Theme.faint : Theme.primary

                                Binding {
                                    target: popVolSlider
                                    property: "value"
                                    value: popoutMpv.muted ? 0 : popoutMpv.volume
                                    when: !popVolSlider.pressed
                                    restoreMode: Binding.RestoreNone
                                }

                                onMoved: {
                                    popoutMpv.muted = false
                                    popoutMpv.volume = Math.round(value)
                                }
                            }

                            PanelBtn {
                                visible: popoutMpv.zoomLevel > 1.01
                                text: qsTr("Sıfırla")
                                onClicked: popoutMpv.resetZoomPan()
                            }
                        }
                    }
                }
            }
        }
    }
}
