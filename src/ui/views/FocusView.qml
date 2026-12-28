pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

// One clip or screenshot in front of the library, with its trim bar and neighbours.
Item {
    id: view

    property bool screenshots: false
    property bool fullscreen: false
    property bool shortcutsActive: true
    property bool editingTitle: false
    property bool marking: false
    property bool immersive: false
    property bool cursorHidden: false
    property bool closing: false
    property int copyLimitMb: 0
    property real volume: 100
    property real speed: 1
    readonly property var speeds: [0.25, 0.5, 0.75, 1, 1.25, 1.5, 2]

    readonly property var strip: view.screenshots ? shotModel : clipModel
    readonly property bool hasItem: editorController.hasMedia && editorController.isScreenshot === view.screenshots
    readonly property var player: playerLoader.item
    readonly property bool playing: view.player !== null && view.player.playing
    readonly property bool compact: view.width < 1280
    readonly property bool narrow: view.width < 1120
    readonly property bool deckInUse: trimBar.dragging || volumeSlider.pressed || itemMenu.visible || speedBox.popup.visible || view.editingTitle
        || clipMedia.copying || copiedTimer.running
    readonly property int sideMargin: 28
    readonly property int row: {
        const revision = view.strip.layoutRevision
        return view.strip.rowOf(editorController.mediaId)
    }
    readonly property bool keysEnabled: view.shortcutsActive && view.hasItem && !view.editingTitle && !view.marking
        && !itemMenu.visible

    readonly property var copyLimits: [
        { value: 0, label: qsTr("Boyut sınırı yok") },
        { value: 10, label: qsTr("En fazla %1 MB").arg(10) },
        { value: 20, label: qsTr("En fazla %1 MB").arg(20) },
        { value: 50, label: qsTr("En fazla %1 MB").arg(50) }
    ]
    readonly property int copyLimitIndex: Math.max(0, view.copyLimits.findIndex(limit => limit.value === view.copyLimitMb))

    signal closeRequested()
    signal editRequested(real mediaId)
    signal fullscreenRequested()
    signal copyLimitPicked(int megabytes)
    signal volumePicked(real volume)

    // Full screen shows only the picture. The deck comes up at the bottom edge and for actions that need it.
    function reveal() {
        view.immersive = false
        view.cursorHidden = false
        if (view.fullscreen)
            idleTimer.restart()
    }

    function pointerMoved() {
        if (!view.fullscreen || enterTimer.running)
            return
        if (pointer.point.position.y >= view.height - deck.height) {
            view.reveal()
            return
        }
        view.cursorHidden = false
        idleTimer.restart()
        if (!view.immersive && !leaveTimer.running)
            leaveTimer.start()
    }

    function hideDeck() {
        if (view.fullscreen && !view.deckInUse)
            view.immersive = true
    }

    function setVolume(volume) {
        if (!view.player)
            return
        view.volumePicked(Math.max(0, Math.min(100, volume)))
        view.player.muted = volume <= 0
    }

    function toggleMuted() {
        if (!view.player)
            return
        if (view.player.muted && view.volume < 1)
            view.setVolume(100)
        else
            view.player.muted = !view.player.muted
    }

    function openRow(row) {
        const id = view.strip.idAt(row)
        if (id > 0 && id !== editorController.mediaId)
            editorController.openMedia(id)
    }

    function step(delta) {
        view.openRow(view.row < 0 ? 0 : view.row + delta)
    }

    function arrowKey(direction) {
        if (view.screenshots)
            view.step(direction)
        else if (view.player)
            view.player.seekRelative(direction * 5)
    }

    // Stays the same from clip to clip until the viewer is closed.
    function setSpeed(speed) {
        view.speed = speed
        if (view.player)
            view.player.playbackSpeed = speed
    }

    function stepSpeed(direction) {
        const next = view.speeds[view.speeds.indexOf(view.speed) + direction]
        if (next !== undefined)
            view.setSpeed(next)
    }

    function copyCurrent() {
        const trimmed = !view.screenshots && editorController.hasTrimRange
        const limited = !view.screenshots && view.copyLimitMb > 0
            && (trimmed || editorController.fileSizeBytes > view.copyLimitMb * 1048576)
        if (trimmed || limited)
            clipMedia.copyRange(editorController.mediaId, editorController.trimStartMs, editorController.trimEndMs,
                                limited ? view.copyLimitMb : 0)
        else
            clipMedia.copyMedia(editorController.mediaId)
    }

    function askRemoval(permanent) {
        if (permanent || configManager.confirmBeforeDelete)
            confirmPanel.ask(1, permanent, function() { view.removeCurrent(permanent) })
        else
            view.removeCurrent(false)
    }

    function neighbour(step) {
        let row = view.row + step
        while (view.strip.isLeaving(view.strip.idAt(row)))
            row += step
        return view.strip.idAt(row)
    }

    // The player lets go of the file a moment after the next one opens.
    function removeCurrent(permanent) {
        const id = editorController.mediaId
        const next = view.neighbour(1) || view.neighbour(-1)
        view.closing = !(next > 0)
        if (view.closing)
            editorController.closeMedia()
        else
            editorController.openMedia(next)
        view.strip.removeSoon(id, permanent)
    }

    Component.onCompleted: clipMedia.loadWaveform(view.screenshots ? 0 : editorController.mediaId)
    onDeckInUseChanged: view.reveal()
    onFullscreenChanged: {
        view.immersive = view.fullscreen
        view.cursorHidden = false
        idleTimer.stop()
        leaveTimer.stop()
        if (view.fullscreen) {
            enterTimer.restart()
            idleTimer.restart()
        }
    }

    HoverHandler {
        id: pointer
        onPointChanged: view.pointerMoved()
    }

    // The window changing its size moves the pointer inside it, which is not the user reaching for the deck.
    Timer {
        id: enterTimer
        interval: 600
    }

    Timer {
        id: leaveTimer
        interval: 500
        onTriggered: {
            if (pointer.point.position.y < view.height - deck.height)
                view.hideDeck()
        }
    }

    Timer {
        id: idleTimer
        interval: 2500
        onTriggered: {
            if (!view.fullscreen)
                return
            view.hideDeck()
            view.cursorHidden = view.immersive && !view.marking
        }
    }

    Connections {
        target: view.strip
        function onLeavingDone() {
            if (view.closing)
                view.closeRequested()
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
        target: appCore
        function onGameActiveChanged() {
            if (appCore.gameActive && view.playing)
                view.player.pause()
        }
    }

    // A tap plays or pauses, holding plays at double speed until it is let go.
    Timer {
        id: spaceHold

        property bool down: false
        property bool fast: false
        property bool wasPlaying: false

        function press() {
            if (spaceHold.down || !view.player)
                return
            spaceHold.down = true
            spaceHold.start()
        }

        function release() {
            if (!spaceHold.down)
                return
            spaceHold.down = false
            spaceHold.stop()
            if (!spaceHold.fast) {
                playPulse.toggle(view.player)
                return
            }
            spaceHold.fast = false
            if (view.player) {
                view.player.playbackSpeed = view.speed
                if (!spaceHold.wasPlaying)
                    view.player.pause()
            }
        }

        interval: 260
        onTriggered: {
            if (!view.player)
                return
            spaceHold.fast = true
            spaceHold.wasPlaying = view.playing
            view.player.playbackSpeed = 2
            if (!spaceHold.wasPlaying)
                view.player.play()
        }
    }

    Connections {
        target: appCore
        function onPlayKeyReleased() { spaceHold.release() }
    }

    Shortcut {
        sequences: windowKeys.keys.play
        autoRepeat: false
        enabled: view.keysEnabled && !view.screenshots
        onActivated: spaceHold.press()
    }
    Shortcut {
        sequences: windowKeys.keys.back
        enabled: view.keysEnabled
        onActivated: view.arrowKey(-1)
    }
    Shortcut {
        sequences: windowKeys.keys.forward
        enabled: view.keysEnabled
        onActivated: view.arrowKey(1)
    }
    Shortcut {
        sequences: windowKeys.keys.previous
        enabled: view.keysEnabled && !view.screenshots
        onActivated: view.step(-1)
    }
    Shortcut {
        sequences: windowKeys.keys.next
        enabled: view.keysEnabled && !view.screenshots
        onActivated: view.step(1)
    }
    Shortcut {
        sequences: windowKeys.keys.slower
        enabled: view.keysEnabled && !view.screenshots
        onActivated: view.stepSpeed(-1)
    }
    Shortcut {
        sequences: windowKeys.keys.faster
        enabled: view.keysEnabled && !view.screenshots
        onActivated: view.stepSpeed(1)
    }
    Shortcut {
        sequences: windowKeys.keys.markStart
        enabled: view.keysEnabled && !view.screenshots
        onActivated: {
            if (view.player)
                editorController.setTrimStartMs(Math.round(view.player.position * 1000))
            view.reveal()
        }
    }
    Shortcut {
        sequences: windowKeys.keys.markEnd
        enabled: view.keysEnabled && !view.screenshots
        onActivated: {
            if (view.player)
                editorController.setTrimEndMs(Math.round(view.player.position * 1000))
            view.reveal()
        }
    }
    Shortcut {
        sequences: windowKeys.keys.remove
        enabled: view.keysEnabled
        onActivated: view.askRemoval(false)
    }
    Shortcut {
        sequences: windowKeys.keys.erase
        enabled: view.keysEnabled
        onActivated: view.askRemoval(true)
    }
    Shortcut {
        sequences: windowKeys.keys.bookmark
        enabled: view.keysEnabled && !view.screenshots
        onActivated: {
            editorController.addBookmark(editorController.currentPlaybackMs)
            view.reveal()
        }
    }
    Shortcut {
        sequences: windowKeys.keys.mute
        enabled: view.keysEnabled && !view.screenshots
        onActivated: view.toggleMuted()
    }
    Shortcut {
        sequences: windowKeys.keys.copy
        enabled: view.keysEnabled && !clipMedia.copying
        onActivated: view.copyCurrent()
    }
    Shortcut {
        sequences: windowKeys.keys.fullscreen
        enabled: view.keysEnabled
        onActivated: view.fullscreenRequested()
    }

    Rectangle {
        anchors.fill: parent
        color: view.fullscreen ? "#000000" : Qt.rgba(0.016, 0.016, 0.02, 0.8)
    }

    MouseArea {
        objectName: "focusBackground"
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: view.cursorHidden ? Qt.BlankCursor : Qt.ArrowCursor
        onWheel: function(wheel) { wheel.accepted = true }
        onClicked: {
            if (view.editingTitle)
                titleField.finish(true)
            else if (!view.fullscreen && !view.marking)
                view.closeRequested()
        }
    }

    Item {
        id: stage
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: view.fullscreen ? parent.bottom : deck.top
        anchors.leftMargin: view.fullscreen ? 0 : 84
        anchors.rightMargin: anchors.leftMargin
        anchors.topMargin: view.fullscreen ? 0 : 16
        anchors.bottomMargin: anchors.topMargin

        Item {
            id: picture

            readonly property real sourceW: Math.max(1, editorController.width)
            readonly property real sourceH: Math.max(1, editorController.height)
            readonly property real fit: Math.min(stage.width / sourceW, stage.height / sourceH)
            readonly property real shown: view.screenshots ? Math.min(1, fit) : fit

            objectName: "focusPicture"
            anchors.centerIn: parent
            width: Math.round(sourceW * shown)
            height: Math.round(sourceH * shown)
            visible: view.hasItem

            Rectangle {
                anchors.fill: parent
                color: Theme.surfaceCard
            }

            Image {
                anchors.fill: parent
                visible: !view.screenshots && (view.player === null || !view.player.loaded)
                source: view.hasItem && !view.screenshots && view.row >= 0 ? view.strip.thumbnailAt(view.row) : ""
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
            }

            Loader {
                id: playerLoader
                anchors.fill: parent
                active: view.hasItem && !view.screenshots

                sourceComponent: MpvItem {
                    volume: view.volume
                    hwdecDisabled: appCore.shouldDisableHwDecode
                    source: editorController.fileUrl
                    trimRangeActive: editorController.hasTrimRange
                    trimStartSec: editorController.trimStartMs / 1000.0
                    trimEndSec: editorController.trimEndMs / 1000.0
                    onLoadedChanged: if (loaded) playbackSpeed = view.speed
                    onDurationChanged: editorController.syncDurationMs(Math.round(duration * 1000))
                    onPositionChanged: editorController.setCurrentPlaybackMs(Math.round(position * 1000))
                }
            }

            Image {
                anchors.fill: parent
                visible: view.screenshots
                source: view.screenshots && view.hasItem ? editorController.fileUrl : ""
                // In steps, so resizing the window does not load the file again for every pixel.
                sourceSize: Qt.size(Math.ceil(view.width * Screen.devicePixelRatio / 160) * 160,
                                    Math.ceil(view.height * Screen.devicePixelRatio / 160) * 160)
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: false
            }

            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                cursorShape: view.cursorHidden ? Qt.BlankCursor : Qt.ArrowCursor
                onClicked: function(mouse) {
                    if (view.editingTitle)
                        titleField.finish(true)
                    else if (mouse.button === Qt.RightButton)
                        itemMenu.popup()
                    else
                        clicks.click(mouse.x, mouse.y)
                }
            }

            ClickCounter {
                id: clicks
                onSingle: playPulse.toggle(view.player)
                onTwice: view.fullscreenRequested()
            }

            Rectangle {
                objectName: "focusFastBadge"
                visible: spaceHold.fast
                anchors.horizontalCenter: parent.horizontalCenter
                y: 18
                width: fastText.implicitWidth + 24
                height: 34
                radius: Theme.pillRadius
                color: Qt.rgba(0.027, 0.027, 0.031, 0.72)

                Text {
                    id: fastText
                    anchors.centerIn: parent
                    text: "2x"
                    font: appCore.titleFont(22)
                    color: Theme.primary
                }
            }

            PlayPulse {
                id: playPulse
                objectName: "focusPlayPulse"
            }

            Loader {
                anchors.fill: parent
                active: view.marking
                sourceComponent: MarkupLayer {
                    shortcutsActive: view.shortcutsActive
                    onSaveRequested: function(strokes) {
                        const saved = editorController.saveMarkup(strokes).length > 0
                        view.marking = false
                        if (saved)
                            view.openRow(0)
                    }
                    onCancelled: view.marking = false
                }
            }
        }
    }

    component SideArrow: StageButton {
        visible: !view.marking && !(view.fullscreen && (view.cursorHidden || !enabled))
        solid: true
        implicitWidth: 44
        implicitHeight: 72
        anchors.verticalCenter: stage.verticalCenter
    }

    SideArrow {
        objectName: "focusPrevious"
        anchors.left: parent.left
        anchors.leftMargin: Math.max(20, stage.x + picture.x - width - 18)
        enabled: view.row > 0
        glyph: "back"
        tip: view.screenshots ? qsTr("Önceki") + windowKeys.tips.back : qsTr("Önceki klip") + windowKeys.tips.previous
        onClicked: view.step(-1)
    }

    SideArrow {
        objectName: "focusNext"
        anchors.right: parent.right
        anchors.rightMargin: Math.max(20, view.width - stage.x - picture.x - picture.width - width - 18)
        enabled: view.row >= 0 && view.row < view.strip.count - 1
        glyph: "forward"
        tip: view.screenshots ? qsTr("Sonraki") + windowKeys.tips.forward : qsTr("Sonraki klip") + windowKeys.tips.next
        onClicked: view.step(1)
    }

    StageButton {
        objectName: "focusClose"
        visible: !view.fullscreen && !view.marking
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.rightMargin: 20
        anchors.topMargin: 16
        implicitHeight: 38
        solid: true
        glyph: "close"
        tip: qsTr("Kapat (Esc)")
        onClicked: view.closeRequested()
    }

    Rectangle {
        id: deck
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: deckColumn.height + 30
        color: view.fullscreen ? Qt.rgba(0.027, 0.027, 0.031, 0.86) : Theme.canvas
        visible: opacity > 0 && view.hasItem
        opacity: view.immersive ? 0 : 1

        Behavior on opacity { NumberAnimation { duration: 180 } }

        MouseArea {
            anchors.fill: parent
            onClicked: titleField.finish(true)
            onWheel: function(wheel) { wheel.accepted = true }
        }

        Column {
            id: deckColumn
            x: view.sideMargin
            y: 14
            width: parent.width - view.sideMargin * 2
            spacing: 14

            RowLayout {
                width: parent.width
                height: 42
                spacing: 8

                StageButton {
                    objectName: "focusPlayButton"
                    visible: !view.screenshots
                    glyph: view.playing ? "pause" : "play"
                    tip: view.playing ? qsTr("Duraklat") : qsTr("Oynat")
                    onClicked: playPulse.toggle(view.player)
                }

                Text {
                    textFormat: Text.PlainText
                    visible: !view.screenshots
                    Layout.leftMargin: 6
                    Layout.rightMargin: 10
                    text: trimBar.timeText(editorController.currentPlaybackMs)
                        + (view.narrow ? "" : " / " + trimBar.timeText(editorController.durationMs))
                    font.family: Theme.fontSans
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    font.features: ({ "tnum": 1 })
                    color: Theme.body
                }

                Item {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 90
                    implicitHeight: titleText.implicitHeight

                    Text {
                        id: titleText
                        textFormat: Text.PlainText
                        visible: !view.editingTitle
                        width: Math.min(implicitWidth, parent.width)
                        text: editorController.title
                        font: appCore.titleFont(view.narrow ? 22 : 30)
                        color: Theme.ink
                        elide: Text.ElideRight

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.IBeamCursor
                            onClicked: titleField.begin()
                        }
                    }

                    Text {
                        textFormat: Text.PlainText
                        visible: !view.editingTitle && width > 110
                        anchors.left: titleText.right
                        anchors.leftMargin: 12
                        anchors.right: parent.right
                        anchors.baseline: titleText.baseline
                        text: {
                            const revision = view.strip.revision
                            return view.row >= 0 ? view.strip.itemAt(view.row).details : editorController.subtitle
                        }
                        font.family: Theme.fontSans
                        font.pixelSize: 14
                        color: Theme.mute
                        elide: Text.ElideRight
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
                            height: 2
                            color: Theme.primary
                        }
                    }
                }

                StageButton {
                    visible: !view.screenshots
                    glyph: view.player && view.player.muted ? "muted" : "volume"
                    tip: (view.player && view.player.muted ? qsTr("Sesi aç") : qsTr("Sesi kapat")) + windowKeys.tips.mute
                    onClicked: view.toggleMuted()

                    WheelHandler {
                        onWheel: function(event) { view.setVolume(view.volume + event.angleDelta.y / 24) }
                    }
                }
                DarkSlider {
                    id: volumeSlider
                    objectName: "focusVolume"
                    visible: !view.screenshots && view.width >= 1000
                    Layout.preferredWidth: view.narrow ? 64 : 104
                    Layout.rightMargin: 6
                    from: 0
                    to: 100
                    stepSize: 1
                    onMoved: view.setVolume(volumeSlider.value)

                    Binding {
                        target: volumeSlider
                        property: "value"
                        value: view.player && view.player.muted ? 0 : view.volume
                        when: !volumeSlider.pressed
                        restoreMode: Binding.RestoreNone
                    }
                    WheelHandler {
                        onWheel: function(event) { view.setVolume(view.volume + event.angleDelta.y / 24) }
                    }
                }
                DarkComboBox {
                    id: speedBox
                    objectName: "focusSpeed"
                    visible: !view.screenshots
                    Layout.preferredWidth: view.narrow ? 72 : 82
                    Layout.preferredHeight: 42
                    boldDisplay: true
                    model: view.speeds.map(speed => speed + "x")
                    currentIndex: view.speeds.indexOf(view.speed)
                    onActivated: function(idx) { view.setSpeed(view.speeds[idx]) }

                    DarkToolTip {
                        targetHovered: speedBox.hovered && !speedBox.popup.visible
                        preferAbove: true
                        text: {
                            const range = [windowKeys.labels.slower, windowKeys.labels.faster].filter(key => key.length > 0)
                            return qsTr("Oynatma hızı") + (range.length > 0 ? " (" + range.join(" / ") + ")" : "")
                        }
                    }
                }
                StageButton {
                    objectName: "focusBookmarkButton"
                    visible: !view.screenshots && !view.compact
                    glyph: "bookmark"
                    tip: qsTr("Anı işaretle") + windowKeys.tips.bookmark
                    onClicked: editorController.addBookmark(editorController.currentPlaybackMs)
                }
                DeleteButton {
                    objectName: "focusClearBookmarks"
                    visible: !view.screenshots && !view.compact && editorController.bookmarks.length > 0
                    glyph: "bookmarkOff"
                    idleTip: qsTr("Yer imlerini temizle")
                    onConfirmed: editorController.clearBookmarks()
                }
                StageButton {
                    visible: !view.narrow
                    glyph: editorController.favorite ? "starFilled" : "star"
                    tip: editorController.favorite ? qsTr("Favorilerden çıkar") : qsTr("Favorilere ekle")
                    onClicked: editorController.toggleFavorite()
                }
                StageButton {
                    visible: !view.compact
                    glyph: "folder"
                    tip: qsTr("Klasörde göster")
                    onClicked: libraryModel.revealInFolder(editorController.filePath)
                }
                DeleteButton {
                    objectName: "focusDeleteButton"
                    visible: !view.compact
                    onConfirmed: view.removeCurrent(false)
                }
                StageButton {
                    id: moreButton
                    visible: view.compact
                    glyph: "more"
                    tip: qsTr("Diğer işlemler")
                    onClicked: itemMenu.popup(moreButton, 0, -itemMenu.implicitHeight - 6)
                }
                StageButton {
                    visible: !view.compact || view.fullscreen
                    glyph: view.fullscreen ? "window" : "full"
                    tip: (view.fullscreen ? qsTr("Tam ekrandan çık") : qsTr("Tam ekran")) + windowKeys.tips.fullscreen
                    onClicked: view.fullscreenRequested()
                }
                StageButton {
                    objectName: "focusEditButton"
                    glyph: "crop"
                    text: view.compact ? "" : (view.screenshots ? qsTr("Kırp") : qsTr("Düzenle"))
                    tip: view.compact ? (view.screenshots ? qsTr("Kırp") : qsTr("Düzenle")) : ""
                    onClicked: view.editRequested(editorController.mediaId)
                }
                StageButton {
                    visible: view.screenshots
                    glyph: "pen"
                    text: qsTr("İşaretle")
                    enabled: !view.marking
                    onClicked: view.marking = true
                }
                DarkComboBox {
                    objectName: "focusCopyLimit"
                    visible: !view.screenshots
                    Layout.preferredWidth: view.narrow ? 112 : 164
                    Layout.preferredHeight: 42
                    boldDisplay: true
                    model: view.copyLimits
                    textRole: "label"
                    valueRole: "value"
                    currentIndex: view.copyLimitIndex
                    popup.width: 164
                    displayText: !view.narrow ? view.copyLimits[view.copyLimitIndex].label
                        : (view.copyLimitMb > 0 ? "≤ " + view.copyLimitMb + " MB" : qsTr("Sınırsız"))
                    onActivated: function(idx) { view.copyLimitPicked(view.copyLimits[idx].value) }
                }
                StageButton {
                    objectName: "focusCopyButton"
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
                            ? qsTr("%1 saniyeyi kopyala").arg((editorController.trimmedDurationMs / 1000).toLocaleString(Qt.locale(appCore.currentLanguage), "f", 1))
                            : qsTr("Klibi kopyala")
                    }
                    onClicked: view.copyCurrent()
                }
            }

            TrimBar {
                id: trimBar
                objectName: "focusTrimBar"
                visible: !view.screenshots
                width: parent.width
                durationMs: editorController.durationMs
                positionMs: editorController.currentPlaybackMs
                startMs: editorController.trimStartMs
                endMs: editorController.trimEndMs
                hasRange: editorController.hasTrimRange
                bookmarks: editorController.bookmarks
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

            ListView {
                id: stripList

                function follow() {
                    stripList.currentIndex = view.strip.rowOf(editorController.mediaId)
                    if (stripList.currentIndex >= 0)
                        stripList.positionViewAtIndex(stripList.currentIndex, ListView.Center)
                }

                objectName: "focusStrip"
                visible: !view.fullscreen && view.height >= 600 && view.strip.count > 1
                width: parent.width
                height: 64
                orientation: ListView.Horizontal
                spacing: 9
                model: view.strip
                reuseItems: true
                cacheBuffer: 0
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                onCountChanged: Qt.callLater(stripList.follow)
                onWidthChanged: Qt.callLater(stripList.follow)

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
                    readonly property bool current: cell.mediaId === editorController.mediaId

                    width: 114
                    height: stripList.height

                    Rectangle {
                        anchors.fill: parent
                        color: Theme.surfaceCard
                    }

                    Image {
                        anchors.fill: parent
                        source: cell.thumbnailUrl
                        sourceSize.width: 260
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        opacity: cell.current || cellMouse.containsMouse ? 1 : 0.6
                    }

                    Rectangle {
                        anchors.fill: parent
                        visible: cell.current
                        color: "transparent"
                        border.width: 2
                        border.color: Theme.primary
                    }

                    DarkToolTip {
                        targetHovered: cellMouse.containsMouse
                        preferAbove: true
                        text: cell.title
                    }

                    MouseArea {
                        id: cellMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            if (!cell.current)
                                editorController.openMedia(cell.mediaId)
                        }
                    }

                    FileDrag {
                        onStarted: clipMedia.dragOut([cell.mediaId])
                    }
                }
            }
        }
    }

    ConfirmPanel {
        id: confirmPanel
    }

    StageMenu {
        id: itemMenu
        mediaId: editorController.mediaId
        filePath: editorController.filePath
        mediaType: editorController.mediaType
        favorite: editorController.favorite
        onEditRequested: view.editRequested(editorController.mediaId)
        onRenameRequested: Qt.callLater(titleField.begin)
        onDeleteRequested: view.removeCurrent(false)
        onEraseRequested: view.askRemoval(true)
        marked: !view.screenshots && editorController.bookmarks.length > 0
        onClearBookmarksRequested: editorController.clearBookmarks()
    }
}
