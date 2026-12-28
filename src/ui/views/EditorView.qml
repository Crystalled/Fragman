pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

Item {
    id: view

    property int cardRadius: 4
    property int controlRadius: 4
    property bool isFullscreen: false

    property string tool: "trim"
    property string exportMode: "lossless"
    property int exportTargetMb: 20
    property string animatedFormat: "webp"
    property int animatedFps: 15
    property string cropPreset: ""
    property int resizeWidth: 1920
    property int resizeHeight: 1080
    property real resizeAspect: 16 / 9
    property bool lockAspect: true

    property int exportJobId: 0
    property string savedPath: ""
    property string saveError: ""
    property bool popoutActive: false
    property bool resumeAfterScrub: false
    property bool deckShown: true

    readonly property bool isVideo: editorController.isVideo
    readonly property MpvItem player: playerLoader.item as MpvItem
    readonly property bool playing: view.player !== null && view.player.playing
    readonly property var zoomTarget: view.isVideo ? view.player : imageView
    readonly property real zoom: view.zoomTarget ? view.zoomTarget.zoomLevel : 1
    readonly property bool overlayDeck: view.isFullscreen && !editorController.cropEnabled
    readonly property bool gpuFast: configManager.exportUseGpuFast && appCore.hasHardwareEncoder

    readonly property real speed: view.player ? view.player.playbackSpeed : 1
    readonly property real volume: view.player ? view.player.volume : 100
    function trackName(title, index) {
        switch (title) {
        case "Game Audio": return qsTr("Oyun sesi")
        case "Chat Audio": return qsTr("Sohbet sesi")
        case "Microphone": return qsTr("Mikrofon")
        case "System Audio": return qsTr("Diğer sesler")
        }
        if (title.startsWith("System Audio "))
            return qsTr("Diğer sesler") + title.slice(12)
        return title.length > 0 ? title : qsTr("Ses izi %1").arg(index + 1)
    }

    readonly property var tracks: view.player ? view.player.audioTracks : []
    readonly property bool silent: view.player !== null
        && (view.player.muted || view.volume < 1 || (view.tracks.length > 0 && !view.tracks.some(track => track.enabled)))
    readonly property bool audioChanged: view.silent || view.volume < 99.5
        || view.tracks.some(track => !track.enabled || Math.abs(track.gainDb) >= 0.05)
    readonly property bool speedChanged: Math.abs(view.speed - 1) >= 0.01
    readonly property bool resized: view.resizeWidth !== editorController.cropPixelRect.width
        || view.resizeHeight !== editorController.cropPixelRect.height
    readonly property real outputSeconds: Math.max(0.1, editorController.trimmedDurationMs / 1000 / Math.max(0.25, view.speed))
    readonly property var sizePlan: view.exportMode === "target_size"
        ? exportQueue.previewTargetSizePlan(Math.min(view.exportTargetMb, view.sizeRange.mostMb), view.outputSeconds, view.silent)
        : null
    readonly property var sizeRange: exportQueue.sizeRange(editorController.fileSizeBytes, editorController.durationMs,
        editorController.trimmedDurationMs, view.outputSeconds, view.silent)
    readonly property bool sizeTooSmall: view.exportMode === "target_size" && view.exportTargetMb < view.sizeRange.leastMb
    readonly property bool sizeTooBig: view.exportMode === "target_size" && view.exportTargetMb > view.sizeRange.mostMb

    readonly property string outputHeadline: {
        if (!view.isVideo)
            return view.resizeWidth + " × " + view.resizeHeight
        if (view.exportMode === "target_size")
            return "≤ " + Math.min(view.exportTargetMb, view.sizeRange.mostMb) + " MB"
        if (view.exportMode === "animated")
            return view.animatedFormat === "gif" ? "GIF" : "WebP"
        if (editorController.cropEnabled || view.speedChanged || editorController.durationMs <= 0)
            return editorController.cropPixelRect.height > 0 && editorController.cropEnabled
                ? editorController.cropPixelRect.width + " × " + editorController.cropPixelRect.height
                : view.speedText(view.speed)
        const megabytes = editorController.fileSizeBytes / 1048576
            * Math.min(1, editorController.trimmedDurationMs / editorController.durationMs)
        return "≈ " + view.megabyteText(megabytes) + " MB"
    }
    readonly property string outputDetail: {
        const parts = []
        if (!view.isVideo)
            return editorController.cropEnabled ? qsTr("Kırpılmış kopya") : qsTr("Yeni kopya")
        parts.push(trimBar.timeText(view.outputSeconds * 1000))
        if (view.speedChanged)
            parts.push(view.speedText(view.speed))
        if (editorController.cropEnabled)
            parts.push(qsTr("kırpılmış"))
        if (view.exportMode !== "animated" && view.silent)
            parts.push(qsTr("sessiz"))
        else if (view.exportMode !== "animated" && view.audioChanged)
            parts.push(qsTr("ses ayarlı"))
        return parts.join("  ·  ")
    }

    readonly property bool textInputFocused: {
        const item = view.Window.activeFocusItem
        return item !== null && item !== undefined && item.acceptableInput !== undefined
    }
    readonly property bool keysEnabled: view.visible && editorController.mediaId > 0 && !view.textInputFocused
    readonly property bool videoKeys: view.keysEnabled && view.isVideo

    signal toggleFullscreenRequested()

    function speedText(value) {
        return String(Number(value.toFixed(2))) + "x"
    }

    function positionMs() {
        return view.player ? Math.round(view.player.position * 1000) : 0
    }

    function resetZoom() {
        imageView.resetZoomPan()
        if (view.player)
            view.player.resetZoomPan()
    }

    function wake() {
        view.deckShown = true
        idleTimer.restart()
    }

    function togglePlay() {
        playPulse.toggle(view.player)
    }

    function markStart() {
        const ms = view.positionMs()
        if (editorController.durationMs > 300 && ms >= editorController.trimEndMs - 200 && ms < editorController.durationMs - 200)
            editorController.setTrimRangeMs(ms, editorController.durationMs)
        else
            editorController.setTrimStartMs(ms)
    }

    function markEnd() {
        const ms = view.positionMs()
        if (ms <= 200)
            return
        if (ms <= editorController.trimStartMs + 200)
            editorController.setTrimRangeMs(0, ms)
        else
            editorController.setTrimEndMs(ms)
    }

    function jumpToBookmark(ms) {
        if (ms >= 0 && view.player)
            view.player.seek(ms / 1000)
    }

    function syncResize(factor) {
        const rect = editorController.cropPixelRect
        const w = rect.width > 0 ? rect.width : Math.max(1, editorController.width)
        const h = rect.height > 0 ? rect.height : Math.max(1, editorController.height)
        view.resizeAspect = w / h
        view.resizeWidth = Math.max(16, Math.round(w * factor))
        view.resizeHeight = Math.max(16, Math.round(h * factor))
    }

    function applyCrop(preset, ratio) {
        view.cropPreset = preset
        if (ratio > 0)
            editorController.applyAspectCrop(ratio)
        else if (!editorController.cropEnabled)
            editorController.setCropNormalized(0.1, 0.1, 0.8, 0.8)
    }

    function megabyteText(megabytes) {
        return megabytes < 10 ? megabytes.toFixed(1) : String(Math.round(megabytes))
    }

    function save() {
        if (view.isVideo && view.sizeTooSmall) {
            view.tool = "format"
            return
        }
        view.savedPath = ""
        view.saveError = ""
        if (!view.isVideo) {
            view.savedPath = editorController.saveEditedScreenshot(view.resizeWidth, view.resizeHeight, false)
            if (view.savedPath.length === 0)
                view.saveError = qsTr("Kopya kaydedilemedi")
            return
        }
        const id = editorController.mediaId
        const start = editorController.hasTrimRange ? editorController.trimStartMs : 0
        const end = editorController.hasTrimRange ? editorController.trimEndMs : editorController.durationMs
        const crop = editorController.cropEnabled ? editorController.cropPixelRect : Qt.rect(0, 0, 0, 0)
        const muted = view.player !== null && view.player.muted
        if (view.exportMode === "target_size")
            view.exportJobId = exportQueue.enqueueTargetSizeExport(id, start, end, view.exportTargetMb, view.gpuFast,
                crop, "", view.speed, view.volume, muted, view.tracks)
        else if (view.exportMode === "animated")
            view.exportJobId = exportQueue.enqueueAnimatedExport(id, start, end, view.animatedFormat, 960,
                view.animatedFps, crop, "", view.speed)
        else
            view.exportJobId = exportQueue.enqueueLosslessTrim(id, start, end, "", view.speed, view.volume, muted,
                view.gpuFast, crop, view.tracks)
        if (view.exportJobId === 0)
            view.saveError = qsTr("Kaynak dosya bulunamadı")
    }

    function openPopoutPlayer() {
        if (!view.isVideo)
            return
        if (view.popoutActive && popoutLoader.item) {
            popoutLoader.item.raise()
            popoutLoader.item.requestActivate()
            return
        }
        if (view.player)
            view.player.pause()
        view.popoutActive = true
    }

    function mediaOpened() {
        view.popoutActive = false
        view.resumeAfterScrub = false
        view.savedPath = ""
        view.saveError = ""
        view.cropPreset = ""
        view.tool = view.isVideo ? (view.tool === "size" ? "trim" : view.tool) : (view.tool === "size" ? "size" : "crop")
        view.resetZoom()
        view.syncResize(1)
        clipMedia.loadWaveform(view.isVideo ? editorController.mediaId : 0)
    }

    Component.onCompleted: view.mediaOpened()
    Component.onDestruction: view.popoutActive = false
    onPlayingChanged: view.wake()
    onIsFullscreenChanged: view.wake()

    QtObject {
        id: imageView

        property real zoomLevel: 1
        property real panX: 0
        property real panY: 0

        function clampPan(value) {
            const limit = Math.max(0, (imageView.zoomLevel - 1) / 2)
            return Math.max(-limit, Math.min(limit, value))
        }
        function zoomAt(factor, normX, normY) {
            const next = Math.max(1, Math.min(6, imageView.zoomLevel * factor))
            const ratio = next / imageView.zoomLevel
            const x = normX - 0.5
            const y = normY - 0.5
            const nextX = x - (x - imageView.panX) * ratio
            const nextY = y - (y - imageView.panY) * ratio
            imageView.zoomLevel = next <= 1.01 ? 1 : next
            imageView.panX = imageView.clampPan(nextX)
            imageView.panY = imageView.clampPan(nextY)
        }
        function panBy(dx, dy) {
            imageView.panX = imageView.clampPan(imageView.panX + dx * imageView.zoomLevel)
            imageView.panY = imageView.clampPan(imageView.panY + dy * imageView.zoomLevel)
        }
        function resetZoomPan() {
            imageView.zoomLevel = 1
            imageView.panX = 0
            imageView.panY = 0
        }
    }

    Timer {
        id: idleTimer
        interval: 2500
        onTriggered: view.deckShown = !view.playing || deckHover.hovered || trimBar.dragging
    }

    Timer {
        id: copiedTimer
        interval: 1800
    }

    Connections {
        target: editorController
        function onMediaChanged() { mediaGuard.check() }
        function onCropChanged() {
            if (editorController.cropEnabled && view.zoom > 1.01)
                view.resetZoom()
            view.syncResize(1)
        }
        function onScreenshotEditedSaved(filePath) {
            if (editorController.isScreenshot && filePath === editorController.filePath) {
                screenshotImage.source = ""
                screenshotImage.source = Qt.binding(() => editorController.isScreenshot ? editorController.fileUrl : "")
            }
        }
    }

    QtObject {
        id: mediaGuard
        property real mediaId: editorController.mediaId

        // Renaming, favouriting and duration updates also announce a media change.
        function check() {
            if (mediaGuard.mediaId === editorController.mediaId)
                return
            mediaGuard.mediaId = editorController.mediaId
            view.mediaOpened()
        }

        Component.onCompleted: mediaGuard.mediaId = editorController.mediaId
    }

    Connections {
        target: exportQueue
        function onJobCompleted(jobId, outputPath) {
            if (jobId === view.exportJobId)
                view.savedPath = outputPath
        }
        function onJobFailed(jobId, errorMessage) {
            if (jobId === view.exportJobId)
                view.saveError = errorMessage
        }
    }

    Connections {
        target: appCore
        function onGameActiveChanged() {
            if (appCore.gameActive && view.playing)
                view.player.pause()
        }
    }

    Shortcut { sequences: windowKeys.keys.play; enabled: view.videoKeys; onActivated: view.togglePlay() }
    Shortcut {
        sequences: windowKeys.keys.editPrevious
        enabled: view.keysEnabled && editorController.hasPreviousMedia
        onActivated: editorController.openPreviousMedia()
    }
    Shortcut {
        sequences: windowKeys.keys.editNext
        enabled: view.keysEnabled && editorController.hasNextMedia
        onActivated: editorController.openNextMedia()
    }
    Shortcut { sequences: windowKeys.keys.frameBack; enabled: view.videoKeys; onActivated: if (view.player) view.player.stepFrameBackward() }
    Shortcut { sequences: windowKeys.keys.frameForward; enabled: view.videoKeys; onActivated: if (view.player) view.player.stepFrameForward() }
    Shortcut { sequences: windowKeys.keys.markStart; enabled: view.videoKeys; onActivated: view.markStart() }
    Shortcut { sequences: windowKeys.keys.markEnd; enabled: view.videoKeys; onActivated: view.markEnd() }
    Shortcut { sequences: windowKeys.keys.mute; enabled: view.videoKeys; onActivated: if (view.player) view.player.muted = !view.player.muted }
    Shortcut { sequences: windowKeys.keys.bookmark; enabled: view.videoKeys; onActivated: editorController.addBookmark(view.positionMs()) }
    Shortcut { sequences: windowKeys.keys.resetZoom; enabled: view.keysEnabled; onActivated: view.resetZoom() }
    Shortcut { sequences: windowKeys.keys.fullscreen; enabled: view.keysEnabled; onActivated: view.toggleFullscreenRequested() }
    Shortcut {
        sequences: windowKeys.keys.save
        enabled: view.keysEnabled && !exportQueue.busy
        onActivated: view.save()
    }

    component Label: Text {
        textFormat: Text.PlainText
        height: 36
        verticalAlignment: Text.AlignVCenter
        font.family: Theme.fontSans
        font.pixelSize: 15
        color: Theme.mute
    }

    component Chip: Button {
        id: chip

        property bool active: false
        property string tip: ""

        height: 36
        implicitHeight: 36
        leftPadding: 14
        rightPadding: 14
        opacity: chip.enabled ? 1 : 0.45

        HoverHandler {
            cursorShape: chip.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        DarkToolTip {
            targetHovered: chip.hovered && chip.tip.length > 0
            preferAbove: true
            text: chip.tip
        }

        contentItem: Text {
            textFormat: Text.PlainText
            text: chip.text
            font.family: Theme.fontSans
            font.pixelSize: 15
            font.weight: Font.DemiBold
            font.features: ({ "tnum": 1 })
            color: chip.active ? Theme.textOnPrimary : Theme.ink
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            radius: Theme.pillRadius
            color: chip.active
                ? Theme.primary
                : (chip.down ? Theme.glassPressed : (chip.hovered ? Theme.glassHover : Theme.glass))
        }
    }

    component NumberField: TextField {
        id: field

        property int modelValue: 0

        width: 74
        height: 36
        text: String(field.modelValue)
        font.family: Theme.fontSans
        font.pixelSize: 15
        font.weight: Font.DemiBold
        color: Theme.ink
        horizontalAlignment: TextInput.AlignHCenter
        verticalAlignment: TextInput.AlignVCenter
        selectByMouse: true
        selectionColor: Theme.primary
        selectedTextColor: Theme.textOnPrimary
        onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => String(field.modelValue))
        Keys.onShortcutOverride: function(event) { event.accepted = event.key === Qt.Key_Escape }
        Keys.onEscapePressed: focus = false
        Keys.onReturnPressed: focus = false
        Keys.onEnterPressed: focus = false

        background: Rectangle {
            radius: Theme.pillRadius
            color: Theme.chip
            border.width: field.activeFocus ? 2 : 0
            border.color: Theme.primary
        }
    }

    component ToolTab: Item {
        id: tab

        objectName: "editorTool_" + tab.name

        property string name: ""
        property string label: ""
        property bool changed: false
        readonly property bool current: view.tool === tab.name

        implicitWidth: tabLabel.implicitWidth
        implicitHeight: 42
        activeFocusOnTab: true
        Accessible.role: Accessible.PageTab
        Accessible.name: tab.label
        Keys.onReturnPressed: view.tool = tab.name

        Text {
            id: tabLabel
            textFormat: Text.PlainText
            anchors.verticalCenter: parent.verticalCenter
            text: tab.label
            font: appCore.titleFont(view.width < 1080 ? 25 : 29)
            color: tab.current || tabMouse.containsMouse || tab.activeFocus ? Theme.ink : Theme.dim
        }

        Rectangle {
            visible: tab.current
            anchors.bottom: parent.bottom
            width: parent.width
            height: 3
            color: Theme.primary
        }

        Rectangle {
            visible: tab.changed
            x: parent.width + 3
            y: 7
            width: 7
            height: 7
            radius: 3.5
            color: Theme.primary
        }

        MouseArea {
            id: tabMouse
            anchors.fill: parent
            anchors.leftMargin: -8
            anchors.rightMargin: -8
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: view.tool = tab.name
        }
    }

    component EdgeButton: StageButton {
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: 46
        implicitHeight: 64
        solid: true
        opacity: canvasHover.hovered ? 1 : 0

        Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.canvas
    }

    Image {
        anchors.fill: parent
        visible: !view.isFullscreen
        source: {
            const list = view.isVideo ? clipModel : shotModel
            const row = list.rowOf(editorController.mediaId)
            return row < 0 ? "" : clipMedia.backdropUrl(list.thumbnailAt(row))
        }
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        opacity: 0.7
    }

    Item {
        id: canvas
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: view.overlayDeck ? parent.bottom : deck.top
        clip: true

        HoverHandler {
            id: canvasHover
            onPointChanged: view.wake()
        }

        Loader {
            id: playerLoader
            anchors.fill: parent
            active: view.isVideo

            sourceComponent: MpvItem {
                hwdecDisabled: appCore.shouldDisableHwDecode
                source: editorController.fileUrl
                trimRangeActive: editorController.hasTrimRange
                trimStartSec: editorController.trimStartMs / 1000.0
                trimEndSec: editorController.trimEndMs / 1000.0
                onDurationChanged: editorController.syncDurationMs(Math.round(duration * 1000))
                onPositionChanged: editorController.setCurrentPlaybackMs(Math.round(position * 1000))
            }
        }

        Image {
            id: screenshotImage
            visible: editorController.isScreenshot
            width: parent.width
            height: parent.height
            source: editorController.isScreenshot ? editorController.fileUrl : ""
            fillMode: Image.PreserveAspectFit
            mipmap: true
            cache: false
            sourceSize: Qt.size(4096, 4096)
            asynchronous: true
            scale: imageView.zoomLevel
            transform: Translate {
                x: imageView.panX * canvas.width
                y: imageView.panY * canvas.height
            }
        }

        ZoomArea {
            anchors.fill: parent
            target: view.zoomTarget
            zoomEnabled: !editorController.cropEnabled
            clickable: view.isVideo && !editorController.cropEnabled
            cursorShape: view.overlayDeck && !view.deckShown
                ? Qt.BlankCursor
                : (zoomed ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor)
                    : (clickable ? Qt.PointingHandCursor : Qt.ArrowCursor))
            onPressed: if (view.textInputFocused) view.forceActiveFocus()
            onTapped: if (clickable) view.togglePlay()
        }

        PlayPulse { id: playPulse }

        CropOverlay {
            objectName: "editorCropOverlay"
            readonly property real fit: Math.min(canvas.width / Math.max(1, editorController.width),
                                                 canvas.height / Math.max(1, editorController.height))
            visible: editorController.cropEnabled
            anchors.centerIn: parent
            width: Math.round(editorController.width * fit)
            height: Math.round(editorController.height * fit)
            aspect: ({ "16:9": 16 / 9, "9:16": 9 / 16, "1:1": 1 })[view.cropPreset] || 0
        }

        EdgeButton {
            anchors.left: parent.left
            anchors.leftMargin: 16
            visible: !editorController.cropEnabled && editorController.hasPreviousMedia && opacity > 0
            glyph: "back"
            tip: qsTr("Önceki: %1").arg(editorController.previousMediaTitle)
            onClicked: editorController.openPreviousMedia()
        }

        EdgeButton {
            anchors.right: parent.right
            anchors.rightMargin: 16
            visible: !editorController.cropEnabled && editorController.hasNextMedia && opacity > 0
            glyph: "forward"
            tip: qsTr("Sonraki: %1").arg(editorController.nextMediaTitle)
            onClicked: editorController.openNextMedia()
        }

        Row {
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 16
            spacing: 6
            visible: opacity > 0
            opacity: !view.overlayDeck || view.deckShown ? 1 : 0

            Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }

            StageButton {
                visible: view.zoom > 1.01
                implicitHeight: 38
                solid: true
                text: qsTr("%%1").arg(Math.round(view.zoom * 100))
                tip: qsTr("Yakınlaştırmayı sıfırla (0)")
                onClicked: view.resetZoom()
            }
            StageButton {
                implicitHeight: 38
                solid: true
                glyph: editorController.favorite ? "starFilled" : "star"
                tip: editorController.favorite ? qsTr("Favorilerden çıkar") : qsTr("Favorilere ekle")
                onClicked: editorController.toggleFavorite()
            }
            StageButton {
                objectName: "popoutPlayerButton"
                visible: view.isVideo
                implicitHeight: 38
                solid: true
                glyph: "popout"
                tip: qsTr("Ayrı pencerede oynat")
                onClicked: view.openPopoutPlayer()
            }
            StageButton {
                objectName: "fullscreenToggleButton"
                implicitHeight: 38
                solid: true
                glyph: view.isFullscreen ? "window" : "full"
                tip: (view.isFullscreen ? qsTr("Tam ekrandan çık") : qsTr("Tam ekran")) + windowKeys.tips.fullscreen
                onClicked: view.toggleFullscreenRequested()
            }
        }
    }

    Rectangle {
        id: deck
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: deckColumn.implicitHeight + 32
        color: Qt.rgba(0.027, 0.027, 0.031, 0.9)
        visible: opacity > 0
        opacity: !view.overlayDeck || view.deckShown ? 1 : 0

        Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }

        HoverHandler {
            id: deckHover
        }

        MouseArea {
            anchors.fill: parent
            onPressed: view.forceActiveFocus()
        }

        Rectangle {
            visible: exportQueue.busy
            width: parent.width * Math.max(0.01, Math.min(1, exportQueue.currentProgress))
            height: 3
            color: Theme.primary
        }

        ColumnLayout {
            id: deckColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.leftMargin: 28
            anchors.rightMargin: 28
            anchors.topMargin: 12
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: view.width < 1080 ? 20 : 28

                ToolTab {
                    visible: view.isVideo
                    name: "trim"
                    label: qsTr("Kes")
                    changed: editorController.hasTrimRange
                }
                ToolTab {
                    name: "crop"
                    label: qsTr("Çerçeve")
                    changed: editorController.cropEnabled
                }
                ToolTab {
                    visible: view.isVideo
                    name: "audio"
                    label: qsTr("Ses")
                    changed: view.audioChanged
                }
                ToolTab {
                    visible: view.isVideo
                    name: "speed"
                    label: qsTr("Hız")
                    changed: view.speedChanged
                }
                ToolTab {
                    visible: view.isVideo
                    name: "format"
                    label: qsTr("Kayıt biçimi")
                    changed: view.exportMode !== "lossless"
                }
                ToolTab {
                    visible: !view.isVideo
                    name: "size"
                    label: qsTr("Boyut")
                    changed: view.resized
                }

                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 42

                    Column {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width
                        spacing: -2

                        Text {
                            textFormat: Text.PlainText
                            width: parent.width
                            horizontalAlignment: Text.AlignRight
                            text: {
                                if (exportQueue.busy)
                                    return qsTr("%%1").arg(Math.round(exportQueue.currentProgress * 100))
                                if (view.saveError.length > 0)
                                    return qsTr("Kaydedilemedi")
                                return view.savedPath.length > 0 ? qsTr("Kaydedildi") : view.outputHeadline
                            }
                            font: appCore.titleFont(26)
                            color: !exportQueue.busy && view.saveError.length > 0 ? Theme.statusDanger : Theme.primary
                            elide: Text.ElideRight
                        }
                        Text {
                            textFormat: Text.PlainText
                            width: parent.width
                            horizontalAlignment: Text.AlignRight
                            text: {
                                if (exportQueue.busy)
                                    return exportQueue.currentJobTitle
                                if (view.saveError.length > 0)
                                    return view.saveError
                                return view.savedPath.length > 0
                                    ? view.savedPath.slice(Math.max(view.savedPath.lastIndexOf("/"), view.savedPath.lastIndexOf("\\")) + 1)
                                    : view.outputDetail
                            }
                            font.family: Theme.fontSans
                            font.pixelSize: 14
                            color: Theme.mute
                            elide: Text.ElideMiddle
                        }
                    }
                }

                Row {
                    spacing: 6

                    StageButton {
                        visible: view.savedPath.length > 0 && !exportQueue.busy
                        glyph: "folder"
                        tip: qsTr("Klasörde göster")
                        onClicked: libraryModel.revealInFolder(view.savedPath)
                    }
                    StageButton {
                        visible: view.savedPath.length > 0 && !exportQueue.busy
                        glyph: copiedTimer.running ? "check" : "copy"
                        tip: qsTr("Dosyayı kopyala")
                        onClicked: {
                            libraryModel.copyFileToClipboard(view.savedPath, view.isVideo ? "clip" : "screenshot")
                            copiedTimer.restart()
                        }
                    }
                    StageButton {
                        visible: exportQueue.busy
                        text: qsTr("İptal")
                        onClicked: exportQueue.cancelActiveJob()
                    }
                    StageButton {
                        objectName: "editorSaveButton"
                        visible: !exportQueue.busy
                        primary: true
                        text: view.savedPath.length > 0 ? qsTr("Yeniden kaydet") : qsTr("Kaydet")
                        enabled: !view.isVideo || !view.sizeTooSmall
                        opacity: enabled ? 1 : 0.35
                        tip: qsTr("Özgün dosya değişmez, yeni bir dosya oluşur (Ctrl+S)")
                        onClicked: view.save()
                    }
                }
            }

            Flow {
                visible: view.tool === "trim"
                Layout.fillWidth: true
                spacing: 8

                Chip {
                    text: qsTr("Buradan başlat")
                    tip: qsTr("Oynatma çizgisinin olduğu yer") + windowKeys.tips.markStart
                    onClicked: view.markStart()
                }
                Chip {
                    text: qsTr("Burada bitir")
                    tip: qsTr("Oynatma çizgisinin olduğu yer") + windowKeys.tips.markEnd
                    onClicked: view.markEnd()
                }
                Chip {
                    visible: editorController.hasTrimRange
                    text: qsTr("Seçimi kaldır")
                    onClicked: editorController.resetTrim()
                }
                Item { width: 14; height: 36 }
                StageButton {
                    visible: editorController.bookmarks.length > 0
                    implicitHeight: 36
                    glyph: "back"
                    tip: qsTr("Önceki yer imi")
                    onClicked: view.jumpToBookmark(editorController.prevBookmarkMs(view.positionMs()))
                }
                StageButton {
                    implicitHeight: 36
                    glyph: "bookmark"
                    text: qsTr("Yer imi ekle")
                    tip: qsTr("Bu anı işaretle") + windowKeys.tips.bookmark
                    onClicked: editorController.addBookmark(view.positionMs())
                }
                StageButton {
                    visible: editorController.bookmarks.length > 0
                    implicitHeight: 36
                    glyph: "forward"
                    tip: qsTr("Sonraki yer imi")
                    onClicked: view.jumpToBookmark(editorController.nextBookmarkMs(view.positionMs()))
                }
                DeleteButton {
                    objectName: "clearBookmarks"
                    visible: editorController.bookmarks.length > 0
                    implicitHeight: 36
                    glyph: "bookmarkOff"
                    idleTip: qsTr("Yer imlerini temizle")
                    onConfirmed: editorController.clearBookmarks()
                }

                Repeater {
                    model: editorController.bookmarks

                    Rectangle {
                        id: markChip

                        required property var modelData

                        width: markTime.implicitWidth + 44
                        height: 36
                        radius: Theme.pillRadius
                        color: markMouse.containsMouse ? Theme.glassHover : Theme.glass

                        Text {
                            id: markTime
                            textFormat: Text.PlainText
                            x: 12
                            anchors.verticalCenter: parent.verticalCenter
                            text: trimBar.timeText(markChip.modelData.timestampMs)
                            font.family: Theme.fontSans
                            font.pixelSize: 15
                            font.weight: Font.DemiBold
                            color: Theme.statusWarning
                        }
                        MouseArea {
                            id: markMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: view.jumpToBookmark(markChip.modelData.timestampMs)
                        }
                        GlyphIcon {
                            anchors.right: parent.right
                            anchors.rightMargin: 9
                            anchors.verticalCenter: parent.verticalCenter
                            width: 14
                            height: 14
                            name: "close"
                            tint: removeMouse.containsMouse ? Theme.ink : Theme.mute

                            MouseArea {
                                id: removeMouse
                                anchors.fill: parent
                                anchors.margins: -9
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: editorController.removeBookmark(markChip.modelData.id)
                            }
                        }
                    }
                }
            }

            Flow {
                visible: view.tool === "crop"
                Layout.fillWidth: true
                spacing: 8

                Chip {
                    text: qsTr("Tam kare")
                    active: !editorController.cropEnabled
                    onClicked: {
                        view.cropPreset = ""
                        editorController.resetCrop()
                    }
                }
                Chip {
                    text: qsTr("Serbest")
                    active: editorController.cropEnabled && (view.cropPreset === "" || view.cropPreset === "free")
                    onClicked: view.applyCrop("free", 0)
                }
                Chip {
                    text: qsTr("Dikey 9:16")
                    active: editorController.cropEnabled && view.cropPreset === "9:16"
                    onClicked: view.applyCrop("9:16", 9 / 16)
                }
                Chip {
                    text: qsTr("Kare 1:1")
                    active: editorController.cropEnabled && view.cropPreset === "1:1"
                    onClicked: view.applyCrop("1:1", 1)
                }
                Chip {
                    text: qsTr("Yatay 16:9")
                    active: editorController.cropEnabled && view.cropPreset === "16:9"
                    onClicked: view.applyCrop("16:9", 16 / 9)
                }
                Label {
                    leftPadding: 8
                    text: editorController.cropEnabled
                        ? qsTr("Çerçeveyi sürükle, köşelerinden boyutlandır")
                        : editorController.width + " × " + editorController.height
                }
            }

            Flow {
                visible: view.tool === "audio"
                Layout.fillWidth: true
                spacing: 8

                Row {
                    spacing: 10
                    rightPadding: 20

                    StageButton {
                        implicitHeight: 36
                        glyph: view.player && view.player.muted ? "muted" : "volume"
                        tip: (view.player && view.player.muted ? qsTr("Sesi aç") : qsTr("Sesi kapat")) + windowKeys.tips.mute
                        onClicked: if (view.player) view.player.muted = !view.player.muted
                    }
                    Label { text: qsTr("Genel") ; color: Theme.ink }
                    DarkSlider {
                        id: volumeSlider
                        width: 110
                        height: 36
                        from: 0
                        to: 100
                        onMoved: {
                            if (!view.player)
                                return
                            view.player.muted = false
                            view.player.volume = Math.round(volumeSlider.value)
                        }

                        Binding {
                            target: volumeSlider
                            property: "value"
                            value: view.player && view.player.muted ? 0 : view.volume
                            when: !volumeSlider.pressed
                            restoreMode: Binding.RestoreNone
                        }
                    }
                    Label {
                        width: 40
                        text: qsTr("%%1").arg(Math.round(volumeSlider.value))
                    }
                }

                Repeater {
                    model: view.tracks

                    Row {
                        id: track

                        required property var modelData
                        required property int index

                        // Undefined for clips without the information, empty when nothing was heard.
                        readonly property var programs: editorController.audioPrograms[track.modelData.title]

                        visible: track.programs === undefined || track.programs.length > 0
                        spacing: 10
                        rightPadding: 20

                        ToggleSwitch {
                            anchors.verticalCenter: parent.verticalCenter
                            checked: track.modelData.enabled
                            onToggled: function(value) { view.player.setTrackEnabled(track.modelData.id, value) }
                        }
                        Label {
                            width: Math.min(implicitWidth, 150)
                            text: track.programs !== undefined ? track.programs.join(", ") : view.trackName(track.modelData.title, track.index)
                            color: track.modelData.enabled ? Theme.ink : Theme.faint
                            elide: Text.ElideRight
                        }
                        DarkSlider {
                            id: gain
                            width: 110
                            height: 36
                            from: -24
                            to: 12
                            notchPosition: 24 / 36
                            enabled: track.modelData.enabled
                            onMoved: {
                                if (gain.pressed)
                                    view.player.previewTrackGainDb(track.modelData.id, gain.value)
                                else
                                    view.player.setTrackGainDb(track.modelData.id, Math.round(gain.value))
                            }
                            onPressedChanged: if (!gain.pressed && view.player) view.player.setTrackGainDb(track.modelData.id, Math.round(gain.value))

                            Binding {
                                target: gain
                                property: "value"
                                value: track.modelData.gainDb
                                when: !gain.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                        Label {
                            width: 50
                            text: (Math.round(gain.value) > 0 ? "+" : "") + Math.round(gain.value) + " dB"
                            color: Math.round(gain.value) === 0 ? Theme.mute : Theme.primary

                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: view.player.setTrackGainDb(track.modelData.id, 0)
                            }
                        }
                    }
                }

                Label {
                    visible: view.player !== null && view.player.loaded && view.tracks.length === 0
                    text: qsTr("Bu dosyada ses yok")
                }
            }

            Flow {
                visible: view.tool === "speed"
                Layout.fillWidth: true
                spacing: 8

                Repeater {
                    model: [0.25, 0.5, 0.75, 1, 1.25, 1.5, 2]

                    Chip {
                        required property real modelData
                        text: modelData === 1 ? qsTr("Normal") : view.speedText(modelData)
                        active: Math.abs(view.speed - modelData) < 0.01
                        onClicked: if (view.player) view.player.playbackSpeed = modelData
                    }
                }
                Label {
                    leftPadding: 8
                    visible: view.speedChanged
                    text: qsTr("Kaydedilen video %1 sürer").arg(trimBar.timeText(view.outputSeconds * 1000))
                }
            }

            Flow {
                visible: view.tool === "format"
                Layout.fillWidth: true
                spacing: 8

                Chip {
                    text: qsTr("Varsayılan kalite")
                    active: view.exportMode === "lossless"
                    onClicked: view.exportMode = "lossless"
                }
                Chip {
                    text: qsTr("Boyut sınırı")
                    active: view.exportMode === "target_size"
                    onClicked: view.exportMode = "target_size"
                }
                Chip {
                    text: qsTr("WebP / GIF")
                    active: view.exportMode === "animated"
                    onClicked: view.exportMode = "animated"
                }
                Item { width: 14; height: 36 }

                Label {
                    visible: view.exportMode === "lossless"
                    text: editorController.cropEnabled || view.speedChanged
                        ? qsTr("Çerçeve veya hız değiştiği için görüntü yeniden kodlanır")
                        : qsTr("Görüntü yeniden kodlanmaz, kalite aynı kalır")
                }

                Repeater {
                    model: view.exportMode === "target_size" ? [10, 20, 50] : []

                    Chip {
                        required property int modelData
                        text: modelData + " MB"
                        active: view.exportTargetMb === modelData
                        onClicked: view.exportTargetMb = modelData
                    }
                }
                NumberField {
                    visible: view.exportMode === "target_size"
                    modelValue: view.exportTargetMb
                    validator: IntValidator { bottom: 1; top: 4096 }
                    onTextEdited: if (acceptableInput) view.exportTargetMb = parseInt(text)
                }
                Label {
                    visible: view.exportMode === "target_size"
                    text: "MB"
                    rightPadding: 14
                }
                Chip {
                    visible: view.exportMode === "target_size" && appCore.hasHardwareEncoder
                    text: view.gpuFast ? qsTr("Hızlı (%1)").arg(appCore.primaryGpuEncoderLabel) : qsTr("En iyi kalite (yavaş)")
                    tip: qsTr("Ekran kartı ile işlemci arasında geçiş yapar")
                    onClicked: appCore.setExportUseGpuFast(!view.gpuFast)
                }
                Label {
                    visible: view.sizePlan !== null
                    leftPadding: 8
                    text: {
                        if (view.sizeTooSmall)
                            return qsTr("Bu uzunluk en az %1 MB tutar").arg(view.sizeRange.leastMb)
                        if (view.sizeTooBig)
                            return qsTr("Klip zaten ≈ %1 MB, daha büyük sınır kaliteyi artırmaz").arg(view.megabyteText(view.sizeRange.sourceMb))
                        return view.sizePlan ? view.sizePlan.summaryText : ""
                    }
                    color: view.sizeTooSmall ? Theme.statusDanger
                        : view.sizeTooBig || (view.sizePlan && view.sizePlan.smartDownscaled) ? Theme.statusWarning : Theme.mute
                }

                Repeater {
                    model: view.exportMode === "animated" ? ["webp", "gif"] : []

                    Chip {
                        required property string modelData
                        text: modelData === "gif" ? "GIF" : "WebP"
                        active: view.animatedFormat === modelData
                        onClicked: view.animatedFormat = modelData
                    }
                }
                Repeater {
                    model: view.exportMode === "animated" ? [15, 24] : []

                    Chip {
                        required property int modelData
                        text: modelData + " FPS"
                        active: view.animatedFps === modelData
                        onClicked: view.animatedFps = modelData
                    }
                }
            }

            Flow {
                visible: view.tool === "size"
                Layout.fillWidth: true
                spacing: 8

                Repeater {
                    model: [1, 0.75, 0.5, 0.25]

                    Chip {
                        required property real modelData
                        text: modelData === 1 ? qsTr("Özgün boyut") : qsTr("%%1").arg(modelData * 100)
                        active: view.resizeWidth === Math.max(16, Math.round(editorController.cropPixelRect.width * modelData))
                            && view.resizeHeight === Math.max(16, Math.round(editorController.cropPixelRect.height * modelData))
                        onClicked: view.syncResize(modelData)
                    }
                }
                Item { width: 14; height: 36 }
                NumberField {
                    modelValue: view.resizeWidth
                    validator: IntValidator { bottom: 16; top: 15360 }
                    onTextEdited: {
                        if (!acceptableInput)
                            return
                        view.resizeWidth = parseInt(text)
                        if (view.lockAspect)
                            view.resizeHeight = Math.max(16, Math.round(view.resizeWidth / view.resizeAspect))
                    }
                }
                Label { text: "×" }
                NumberField {
                    modelValue: view.resizeHeight
                    validator: IntValidator { bottom: 16; top: 8640 }
                    onTextEdited: {
                        if (!acceptableInput)
                            return
                        view.resizeHeight = parseInt(text)
                        if (view.lockAspect)
                            view.resizeWidth = Math.max(16, Math.round(view.resizeHeight * view.resizeAspect))
                    }
                }
                Chip {
                    text: qsTr("Oranı koru")
                    active: view.lockAspect
                    onClicked: {
                        view.resizeAspect = view.resizeWidth / Math.max(1, view.resizeHeight)
                        view.lockAspect = !view.lockAspect
                    }
                }
            }

            RowLayout {
                visible: view.isVideo
                Layout.fillWidth: true
                Layout.topMargin: 4
                spacing: 22

                ColumnLayout {
                    Layout.fillWidth: false
                    spacing: 6

                    Row {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 4

                        StageButton {
                            anchors.verticalCenter: parent.verticalCenter
                            implicitHeight: 36
                            glyph: "stepBack"
                            tip: qsTr("Bir kare geri") + windowKeys.tips.frameBack
                            onClicked: if (view.player) view.player.stepFrameBackward()
                        }
                        StageButton {
                            objectName: "editorPlayButton"
                            implicitWidth: 64
                            implicitHeight: 52
                            glyph: view.playing ? "pause" : "play"
                            tip: view.playing ? qsTr("Duraklat") : qsTr("Oynat")
                            onClicked: view.togglePlay()
                        }
                        StageButton {
                            anchors.verticalCenter: parent.verticalCenter
                            implicitHeight: 36
                            glyph: "stepForward"
                            tip: qsTr("Bir kare ileri") + windowKeys.tips.frameForward
                            onClicked: if (view.player) view.player.stepFrameForward()
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.alignment: Qt.AlignHCenter
                        text: trimBar.timeText(editorController.currentPlaybackMs) + " / " + trimBar.timeText(editorController.durationMs)
                        font.family: Theme.fontSans
                        font.pixelSize: 15
                        font.weight: Font.Medium
                        font.features: ({ "tnum": 1 })
                        color: Theme.ink
                    }
                }

                TrimBar {
                    id: trimBar
                    objectName: "editorTimeline"
                    Layout.fillWidth: true
                    implicitHeight: 64
                    durationMs: editorController.durationMs
                    positionMs: editorController.currentPlaybackMs
                    startMs: editorController.trimStartMs
                    endMs: editorController.trimEndMs
                    hasRange: editorController.hasTrimRange
                    bookmarks: editorController.bookmarks
                    onDraggingChanged: {
                        if (!view.player)
                            return
                        if (trimBar.dragging) {
                            view.resumeAfterScrub = view.player.playing
                            view.player.pause()
                        } else if (view.resumeAfterScrub) {
                            view.resumeAfterScrub = false
                            view.player.play()
                        }
                    }
                    onHoveredChanged: if (hovered && view.player) view.player.prepareScrub()
                    onSeekRequested: function(ms, settled) {
                        if (view.player)
                            view.player.scrub(ms / 1000, settled)
                    }
                    onRangeRequested: function(startMs, endMs) {
                        editorController.setTrimRangeMs(Math.round(startMs), Math.round(endMs))
                    }
                    onRangeCleared: editorController.resetTrim()
                }
            }
        }
    }

    Loader {
        id: popoutLoader
        active: view.popoutActive && view.isVideo

        sourceComponent: PopoutPlayer {
            Component.onCompleted: {
                if (!view.player)
                    return
                startPosition = view.player.position
                startSpeed = view.speed
                startVolume = view.volume
                startMuted = view.player.muted
            }
            source: editorController.fileUrl
            clipTitle: editorController.title
            onClosed: view.popoutActive = false
        }
    }
}
