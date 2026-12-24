pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ClipStudio.UI

Item {
    id: view

    property bool screenshots: false
    property bool fullscreen: false
    property int topInset: Theme.topBarHeight
    property bool shortcutsActive: true
    property bool editingTitle: false
    property bool marking: false
    property bool playOnLoad: false

    readonly property var strip: view.screenshots ? shotModel : clipModel
    readonly property bool hasItem: editorController.hasMedia && editorController.isScreenshot === view.screenshots
    readonly property var player: playerLoader.item
    readonly property bool playing: view.player !== null && view.player.playing
    readonly property bool compact: view.width < 1120
    readonly property int sideMargin: 28
    readonly property bool keysEnabled: view.shortcutsActive && view.hasItem && !view.editingTitle && !view.marking
        && !itemMenu.visible
    property bool immersive: false

    signal openLibraryRequested()
    signal editRequested(real mediaId)
    signal fullscreenRequested()

    function wake() {
        view.immersive = false
        if (view.playing)
            idleTimer.restart()
    }

    function openRow(row) {
        const id = view.strip.idAt(row)
        if (id > 0 && id !== editorController.mediaId)
            editorController.openMedia(id)
    }

    function step(delta) {
        const row = view.strip.rowOf(editorController.mediaId)
        view.openRow(row < 0 ? 0 : row + delta)
    }

    function ensureItem() {
        if (!view.hasItem || view.strip.rowOf(editorController.mediaId) < 0) {
            if (view.strip.count > 0)
                editorController.openMedia(view.strip.idAt(0))
            else if (editorController.hasMedia)
                editorController.closeMedia()
        }
        clipMedia.loadWaveform(view.screenshots ? 0 : editorController.mediaId)
    }

    function copyCurrent() {
        if (view.screenshots || !editorController.hasTrimRange)
            clipMedia.copyMedia(editorController.mediaId)
        else
            clipMedia.copyRange(editorController.mediaId, editorController.trimStartMs, editorController.trimEndMs)
    }

    function removeCurrent() {
        const id = editorController.mediaId
        const row = view.strip.rowOf(id)
        const next = view.strip.idAt(row + 1) || view.strip.idAt(row - 1)
        if (next > 0)
            editorController.openMedia(next)
        else
            editorController.closeMedia()
        deleteTimer.mediaId = id
        deleteTimer.attempts = 0
        deleteTimer.restart()
    }

    Component.onCompleted: view.ensureItem()
    onPlayingChanged: view.wake()

    Timer {
        id: idleTimer
        interval: 2500
        onTriggered: view.immersive = view.playing && !controlsHover.hovered && !trimBar.dragging
            && !itemMenu.visible && !view.editingTitle
        onRunningChanged: if (!running && !view.immersive && view.playing) idleTimer.restart()
    }

    Timer {
        id: deleteTimer
        property real mediaId: 0
        property int attempts: 0
        interval: 200
        onTriggered: {
            deleteTimer.attempts += 1
            if (!libraryModel.deleteItem(deleteTimer.mediaId, true) && deleteTimer.attempts < 10)
                deleteTimer.restart()
        }
    }

    Timer {
        id: copiedTimer
        interval: 1800
    }

    Connections {
        target: clipMedia
        function onCopied() { copiedTimer.restart() }
    }

    Connections {
        target: editorController
        function onMediaChanged() {
            clipMedia.loadWaveform(view.screenshots ? 0 : editorController.mediaId)
            stripList.follow()
        }
    }

    Connections {
        target: view.strip
        function onCountChanged() {
            if (!view.hasItem)
                Qt.callLater(view.ensureItem)
            stripList.follow()
        }
    }

    Connections {
        target: appCore
        function onReplayClipIndexed(mediaId) {
            if (!view.screenshots && !view.playing && !editorController.hasTrimRange && !view.editingTitle
                && clipModel.rowOf(editorController.mediaId) <= 1)
                editorController.openMedia(mediaId)
        }
        function onGameActiveChanged() {
            if (appCore.gameActive && view.playing)
                view.player.pause()
        }
    }

    Shortcut {
        sequences: ["Space"]
        enabled: view.keysEnabled && !view.screenshots
        onActivated: if (view.player) view.player.togglePlayPause()
    }
    Shortcut {
        sequences: ["Left"]
        enabled: view.keysEnabled
        onActivated: view.step(-1)
    }
    Shortcut {
        sequences: ["Right"]
        enabled: view.keysEnabled
        onActivated: view.step(1)
    }
    Shortcut {
        sequences: ["Shift+Left"]
        enabled: view.keysEnabled && !view.screenshots
        onActivated: if (view.player) view.player.seekRelative(-5)
    }
    Shortcut {
        sequences: ["Shift+Right"]
        enabled: view.keysEnabled && !view.screenshots
        onActivated: if (view.player) view.player.seekRelative(5)
    }
    Shortcut {
        sequences: ["I"]
        enabled: view.keysEnabled && !view.screenshots
        onActivated: if (view.player) editorController.setTrimStartMs(Math.round(view.player.position * 1000))
    }
    Shortcut {
        sequences: ["O"]
        enabled: view.keysEnabled && !view.screenshots
        onActivated: if (view.player) editorController.setTrimEndMs(Math.round(view.player.position * 1000))
    }
    Shortcut {
        sequences: ["M"]
        enabled: view.keysEnabled && !view.screenshots
        onActivated: if (view.player) view.player.muted = !view.player.muted
    }
    Shortcut {
        sequences: [StandardKey.Copy]
        enabled: view.keysEnabled && !clipMedia.copying
        onActivated: view.copyCurrent()
    }
    Shortcut {
        sequences: ["F"]
        enabled: view.keysEnabled
        onActivated: view.fullscreenRequested()
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.canvas
    }

    Item {
        id: picture

        readonly property bool showWhole: view.fullscreen || view.playing || view.marking
        readonly property real sourceW: Math.max(1, editorController.width)
        readonly property real sourceH: Math.max(1, editorController.height)
        readonly property bool partial: view.screenshots
            && (picture.sourceW < 1100 || picture.sourceW / picture.sourceH < 1.5 || picture.sourceW / picture.sourceH > 2.5)
        readonly property real areaTop: picture.showWhole && !view.marking ? 0 : view.topInset
        readonly property real areaH: view.height - picture.areaTop - (picture.partial || view.marking ? bottomPanel.height + 24 : 0)
        readonly property real pictureScale: {
            const fit = Math.min(view.width / picture.sourceW, picture.areaH / picture.sourceH)
            if (picture.partial)
                return Math.min(1, fit * 0.94)
            if (picture.showWhole)
                return fit
            return Math.max(view.width / picture.sourceW, picture.areaH * 0.7 / picture.sourceH)
        }

        width: Math.round(picture.sourceW * picture.pictureScale)
        height: Math.round(picture.sourceH * picture.pictureScale)
        x: Math.round((view.width - width) / 2)
        y: picture.partial || picture.showWhole
            ? Math.round(picture.areaTop + (picture.areaH - height) / 2)
            : picture.areaTop
        visible: view.hasItem

        Behavior on width { enabled: glide.running; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
        Behavior on height { enabled: glide.running; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
        Behavior on x { enabled: glide.running; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
        Behavior on y { enabled: glide.running; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }

        onShowWholeChanged: glide.restart()

        Timer {
            id: glide
            interval: 260
        }

        Image {
            anchors.fill: parent
            visible: !view.screenshots && (view.player === null || !view.player.loaded)
            source: view.hasItem ? clipModel.thumbnailAt(Math.max(0, clipModel.rowOf(editorController.mediaId))) : ""
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
        }

        Loader {
            id: playerLoader
            anchors.fill: parent
            active: view.hasItem && !view.screenshots

            sourceComponent: MpvItem {
                hwdecDisabled: appCore.shouldDisableHwDecode
                source: editorController.fileUrl
                trimRangeActive: editorController.hasTrimRange
                trimStartSec: editorController.trimStartMs / 1000.0
                trimEndSec: editorController.trimEndMs / 1000.0
                onLoadedChanged: {
                    if (loaded && view.playOnLoad) {
                        view.playOnLoad = false
                        play()
                    }
                }
                onDurationChanged: editorController.syncDurationMs(Math.round(duration * 1000))
                onPositionChanged: editorController.setCurrentPlaybackMs(Math.round(position * 1000))
            }
        }

        Image {
            id: shotImage
            anchors.fill: parent
            visible: view.screenshots
            source: view.screenshots && view.hasItem ? editorController.fileUrl : ""
            sourceSize.width: Math.min(picture.sourceW, Math.ceil(view.width * Screen.devicePixelRatio))
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            cache: false
        }
    }

    MouseArea {
        id: stageArea
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: view.immersive ? Qt.BlankCursor : Qt.ArrowCursor
        onPositionChanged: view.wake()
        onClicked: function(mouse) {
            if (view.editingTitle) {
                titleField.finish(true)
                return
            }
            if (!view.hasItem)
                return
            if (mouse.button === Qt.RightButton)
                itemMenu.popup()
            else if (view.player)
                view.player.togglePlayPause()
        }
        onDoubleClicked: function(mouse) {
            if (mouse.button === Qt.LeftButton && view.hasItem)
                view.fullscreenRequested()
        }
    }

    Rectangle {
        id: shade
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: bottomPanel.height + (view.screenshots ? 150 : 200)
        visible: opacity > 0
        opacity: view.immersive ? 0 : 1
        gradient: Gradient {
            GradientStop { position: 0.0; color: "transparent" }
            GradientStop { position: 0.52; color: Qt.rgba(0.027, 0.027, 0.031, 0.77) }
            GradientStop { position: 0.80; color: Theme.canvas }
        }

        Behavior on opacity { NumberAnimation { duration: 180 } }
    }

    Loader {
        id: markLoader
        anchors.fill: picture
        active: view.marking
        sourceComponent: MarkupLayer {
            onFinished: function(saved) {
                view.marking = false
                if (saved)
                    view.openRow(0)
            }
        }
    }

    Column {
        id: emptyNote
        anchors.centerIn: parent
        visible: !view.hasItem && view.strip.count === 0
        spacing: 10

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: view.screenshots ? qsTr("Henüz ekran görüntüsü yok") : qsTr("Henüz klip yok")
            font: appCore.titleFont(52)
            color: Theme.ink
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: view.screenshots
                ? qsTr("Aldığın ekran görüntüleri burada açılır.")
                : qsTr("Oyundayken %1 tuşlarına bas, son %2 saniye burada açılır.")
                    .arg(appCore.saveReplayShortcut).arg(configManager.replayDurationSec)
            font.family: Theme.fontSans
            font.pixelSize: 16
            color: Theme.mute
        }
    }

    Column {
        id: bottomPanel
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: view.sideMargin
        anchors.rightMargin: view.sideMargin
        anchors.bottomMargin: 26
        spacing: 20
        visible: opacity > 0 && view.hasItem
        opacity: view.immersive ? 0 : 1

        Behavior on opacity { NumberAnimation { duration: 180 } }

        HoverHandler {
            id: controlsHover
        }

        RowLayout {
            width: parent.width
            spacing: 8

            Item {
                Layout.fillWidth: true
                Layout.minimumWidth: 120
                Layout.alignment: Qt.AlignBottom
                implicitHeight: titleText.implicitHeight

                Text {
                    id: titleText
                    visible: !view.editingTitle
                    width: Math.min(implicitWidth, parent.width - (subtitleText.visible ? subtitleText.implicitWidth + 24 : 0))
                    text: editorController.title
                    font: appCore.titleFont(view.compact ? 50 : 72)
                    lineHeight: 0.9
                    color: Theme.ink
                    elide: Text.ElideRight

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.IBeamCursor
                        hoverEnabled: true
                        onPositionChanged: view.wake()
                        onClicked: titleField.begin()
                    }
                }

                Text {
                    id: subtitleText
                    visible: !view.editingTitle && text.length > 0
                    anchors.left: titleText.right
                    anchors.leftMargin: 18
                    anchors.baseline: titleText.baseline
                    text: editorController.subtitle
                    font.family: Theme.fontSans
                    font.pixelSize: 16
                    color: Qt.rgba(1, 1, 1, 0.78)
                }

                TextInput {
                    id: titleField

                    function begin() {
                        text = editorController.title
                        view.editingTitle = true
                        forceActiveFocus()
                        selectAll()
                    }

                    function finish(save) {
                        if (!view.editingTitle)
                            return
                        view.editingTitle = false
                        if (save && text !== editorController.title)
                            editorController.setTitle(text)
                        focus = false
                    }

                    objectName: "clipTitleField"
                    visible: view.editingTitle
                    width: parent.width
                    clip: true
                    font: titleText.font
                    color: Theme.ink
                    selectionColor: Theme.primary
                    selectedTextColor: Theme.textOnPrimary
                    maximumLength: 120
                    onAccepted: titleField.finish(true)
                    onActiveFocusChanged: if (!activeFocus) titleField.finish(true)
                    Keys.onShortcutOverride: function(event) { event.accepted = event.key === Qt.Key_Escape }
                    Keys.onEscapePressed: titleField.finish(false)

                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: 3
                        color: Theme.primary
                    }
                }
            }

            StageButton {
                visible: !view.screenshots
                Layout.alignment: Qt.AlignBottom
                glyph: view.player && view.player.muted ? "muted" : "volume"
                tip: view.player && view.player.muted ? qsTr("Sesi aç") : qsTr("Sesi kapat, tekerlekle ayarla")
                onClicked: if (view.player) view.player.muted = !view.player.muted

                WheelHandler {
                    onWheel: function(event) {
                        if (view.player)
                            view.player.volume = Math.max(0, Math.min(100, view.player.volume + event.angleDelta.y / 24))
                    }
                }
            }

            StageButton {
                Layout.alignment: Qt.AlignBottom
                glyph: editorController.favorite ? "starFilled" : "star"
                tip: editorController.favorite ? qsTr("Favorilerden çıkar") : qsTr("Favorilere ekle")
                onClicked: editorController.toggleFavorite()
            }

            StageButton {
                id: moreButton
                Layout.alignment: Qt.AlignBottom
                glyph: "more"
                tip: qsTr("Diğer işlemler")
                onClicked: itemMenu.popup(moreButton, 0, -itemMenu.implicitHeight - 6)
            }

            StageButton {
                visible: !view.screenshots
                objectName: "stagePlayButton"
                Layout.alignment: Qt.AlignBottom
                glyph: view.playing ? "pause" : "play"
                text: view.compact ? "" : (view.playing ? qsTr("Duraklat") : qsTr("Oynat"))
                tip: view.compact ? (view.playing ? qsTr("Duraklat") : qsTr("Oynat")) : ""
                onClicked: if (view.player) view.player.togglePlayPause()
            }

            StageButton {
                visible: !view.screenshots
                objectName: "allClipsButton"
                Layout.alignment: Qt.AlignBottom
                glyph: "grid"
                text: view.compact ? "" : qsTr("Tüm klipler")
                tip: view.compact ? qsTr("Tüm klipler") : ""
                onClicked: view.openLibraryRequested()
            }

            StageButton {
                visible: view.screenshots
                Layout.alignment: Qt.AlignBottom
                glyph: "crop"
                text: qsTr("Kırp")
                onClicked: view.editRequested(editorController.mediaId)
            }

            StageButton {
                visible: view.screenshots
                Layout.alignment: Qt.AlignBottom
                glyph: "pen"
                text: qsTr("İşaretle")
                enabled: !view.marking
                onClicked: view.marking = true
            }

            StageButton {
                objectName: "stageCopyButton"
                Layout.alignment: Qt.AlignBottom
                primary: true
                enabled: !clipMedia.copying
                glyph: copiedTimer.running ? "check" : "copy"
                text: {
                    if (clipMedia.copying)
                        return qsTr("Hazırlanıyor…")
                    if (copiedTimer.running)
                        return qsTr("Kopyalandı")
                    if (view.screenshots)
                        return qsTr("Kopyala")
                    return editorController.hasTrimRange
                        ? qsTr("%1 saniyeyi kopyala").arg(Math.max(1, Math.round(editorController.trimmedDurationMs / 1000)))
                        : qsTr("Klibi kopyala")
                }
                onClicked: view.copyCurrent()
            }
        }

        TrimBar {
            id: trimBar
            visible: !view.screenshots
            width: parent.width
            durationMs: editorController.durationMs
            positionMs: editorController.currentPlaybackMs
            startMs: editorController.trimStartMs
            endMs: editorController.trimEndMs
            hasRange: editorController.hasTrimRange
            onSeekRequested: function(ms, settled) {
                if (!view.player)
                    return
                if (settled || !seekLimiter.running) {
                    view.player.seek(ms / 1000)
                    seekLimiter.restart()
                }
            }
            onRangeRequested: function(startMs, endMs) {
                editorController.setTrimRangeMs(Math.round(startMs), Math.round(endMs))
            }
            onRangeCleared: editorController.resetTrim()

            Timer {
                id: seekLimiter
                interval: 45
            }
        }

        ListView {
            id: stripList

            readonly property int slots: Math.max(5, Math.min(12, Math.round(width / 173)))
            readonly property real cellW: (width + spacing) / slots - spacing

            function follow() {
                stripList.currentIndex = view.strip.rowOf(editorController.mediaId)
                if (stripList.currentIndex >= 0)
                    stripList.positionViewAtIndex(stripList.currentIndex, ListView.Contain)
            }

            objectName: "stageStrip"
            width: parent.width
            height: Math.round(cellW * 9 / 16)
            orientation: ListView.Horizontal
            spacing: 10
            model: view.strip
            reuseItems: true
            cacheBuffer: 0
            boundsBehavior: Flickable.StopAtBounds
            clip: false
            onCountChanged: Qt.callLater(stripList.follow)
            Component.onCompleted: stripList.follow()

            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: function(event) {
                    const delta = event.angleDelta.x !== 0 ? event.angleDelta.x : event.angleDelta.y
                    const limit = Math.max(0, stripList.contentWidth - stripList.width)
                    stripList.contentX = Math.max(0, Math.min(limit, stripList.contentX - delta * 1.5))
                }
            }

            delegate: Item {
                id: cell

                required property real mediaId
                required property string thumbnailUrl
                required property string title
                required property string subtitle
                readonly property bool current: cell.mediaId === editorController.mediaId

                width: stripList.cellW
                height: stripList.height
                visible: x + width > stripList.contentX + 1 && x < stripList.contentX + stripList.width - 1

                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -4
                    visible: cell.current
                    radius: 6
                    color: "transparent"
                    border.width: 2
                    border.color: Theme.primary
                }

                Rectangle {
                    anchors.fill: parent
                    color: Theme.surfaceElevated
                }

                Image {
                    anchors.fill: parent
                    source: cell.thumbnailUrl
                    sourceSize.width: 260
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    opacity: cell.current || cellMouse.containsMouse ? 1 : 0.7
                }

                DarkToolTip {
                    targetHovered: cellMouse.containsMouse
                    preferAbove: true
                    text: cell.subtitle.length > 0 ? cell.title + "  ·  " + cell.subtitle : cell.title
                }

                MouseArea {
                    id: cellMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onPositionChanged: view.wake()
                    onClicked: {
                        if (!cell.current)
                            editorController.openMedia(cell.mediaId)
                    }
                }
            }
        }
    }

    StageMenu {
        id: itemMenu
        mediaId: editorController.mediaId
        filePath: editorController.filePath
        mediaType: editorController.mediaType
        favorite: editorController.favorite
        onEditRequested: view.editRequested(editorController.mediaId)
        onRenameRequested: Qt.callLater(titleField.begin)
        onSizedCopyRequested: function(megabytes) {
            clipMedia.copyRange(editorController.mediaId, editorController.trimStartMs, editorController.trimEndMs, megabytes)
        }
        onDeleteRequested: view.removeCurrent()
    }
}
