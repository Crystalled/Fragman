pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

ApplicationWindow {
    id: root

    // 0 clips, 1 screenshots, 2 settings, 3 editor, 4 home
    readonly property int homeTab: 4
    property int activeTab: configManager.startPage === "clips" ? 0 : root.homeTab
    property int previousTab: root.homeTab
    property bool editorFullscreen: false
    property int _preFullscreenVisibility: Window.Windowed
    property var navHistory: []
    property int navIndex: 0
    property bool _restoringHistory: false

    property bool viewerOpen: false
    property bool viewerScreenshot: false
    property bool viewerMarking: false
    readonly property bool viewerPage: root.activeTab !== 2 && root.activeTab !== 3
    property int copyLimitMb: 0
    property string settingsCategory: "replay"
    readonly property bool canFullscreen: activeTab === 3 || (viewerOpen && viewerPage)

    readonly property int cornerRadiusCard: Theme.cardRadius(configManager.cornerRadiusPreset)
    readonly property int cornerRadiusControl: Theme.controlRadius(configManager.cornerRadiusPreset)

    function openCommandPalette() {
        commandPalette.open()
    }

    function enterEditorFullscreen() {
        if (!root.canFullscreen || root.editorFullscreen) {
            return
        }
        root._preFullscreenVisibility = (root.visibility === Window.Maximized)
            ? Window.Maximized
            : Window.Windowed
        root.editorFullscreen = true
        root.showFullScreen()
    }

    function exitEditorFullscreen() {
        if (!root.editorFullscreen) {
            return
        }
        root.editorFullscreen = false
        if (root._preFullscreenVisibility === Window.Maximized) {
            root.showMaximized()
        } else {
            root.showNormal()
        }
    }

    function toggleEditorFullscreen() {
        if (!fullscreenFade.running && (root.editorFullscreen || root.canFullscreen))
            fullscreenFade.start()
    }

    function pushHistory(tab, mediaId) {
        var cur = null
        var nextList = null
        if (root._restoringHistory) {
            return
        }
        cur = root.navHistory[root.navIndex]
        if (cur && cur.tab === tab && (cur.mediaId || 0) === (mediaId || 0)) {
            return
        }
        nextList = root.navHistory.slice(0, root.navIndex + 1)
        nextList.push({ tab: tab, mediaId: mediaId || 0 })
        if (nextList.length > 50) {
            nextList.shift()
        }
        root.navHistory = nextList
        root.navIndex = nextList.length - 1
    }

    function applyHistoryEntry(entry) {
        if (!entry) {
            return
        }
        root._restoringHistory = true
        if (root.editorFullscreen && entry.tab !== 3) {
            root.exitEditorFullscreen()
        }
        if (entry.tab === 3 && entry.mediaId > 0) {
            if (editorController.openMedia(entry.mediaId)) {
                if (root.activeTab !== 3) {
                    root.previousTab = root.activeTab
                }
                root.activeTab = 3
            } else {
                root.activeTab = 0
            }
        } else {
            if (entry.tab !== root.previousTab)
                root.closeViewer()
            root.activeTab = entry.tab
        }
        root._restoringHistory = false
    }

    function navigateBack() {
        if (root.editorFullscreen) {
            root.exitEditorFullscreen()
            return
        }
        if (root.viewerOpen && root.activeTab !== 3) {
            root.closeViewer()
            return
        }
        if (root.navIndex > 0) {
            root.navIndex = root.navIndex - 1
            root.applyHistoryEntry(root.navHistory[root.navIndex])
            return
        }
        if (root.activeTab === 3) {
            root.closeEditor()
        }
    }

    function navigateForward() {
        if (root.navIndex >= root.navHistory.length - 1) {
            return
        }
        root.navIndex = root.navIndex + 1
        root.applyHistoryEntry(root.navHistory[root.navIndex])
    }

    function openInEditor(mediaId) {
        // Keeps the trim range when the clip is already open in the viewer.
        if (editorController.mediaId === mediaId || editorController.openMedia(mediaId)) {
            if (root.activeTab !== 3) {
                root.previousTab = root.activeTab
            }
            root.activeTab = 3
            root.pushHistory(3, mediaId)
        }
    }

    function closeEditor() {
        root.exitEditorFullscreen()
        root.activeTab = root.previousTab
    }

    objectName: "mainWindow"
    visible: true
    flags: Qt.Window | Qt.FramelessWindowHint
    onActiveTabChanged: {
        if (!root.canFullscreen && root.editorFullscreen) {
            root.exitEditorFullscreen()
        }
        if (!root._restoringHistory && root.activeTab !== 3) {
            root.pushHistory(root.activeTab, 0)
        }
        if (appCore && appCore.hotkeyCaptureActive) {
            appCore.cancelHotkeyCapture()
        }
        if (appCore) {
            if (root.activeTab === 2)
                appCore.refreshAudioSources()
            appCore.requestUiMemoryTrim()
        }
    }
    onActiveChanged: {
        if (!active && appCore && appCore.hotkeyCaptureActive) {
            appCore.cancelHotkeyCapture()
        }
    }
    width: configManager.windowWidth
    height: configManager.windowHeight
    minimumWidth: 880
    minimumHeight: 560
    color: Theme.canvas
    title: "Fragman"

    Component.onCompleted: {
        Theme.fontSans = configManager.fontFamily
        root.navHistory = [{ tab: root.activeTab, mediaId: 0 }]
        root.navIndex = 0
    }

    Connections {
        target: configManager
        function onAppearanceChanged() {
            Theme.fontSans = configManager.fontFamily
        }
    }

    Connections {
        target: appCore
        function onNavigateBackRequested() {
            root.navigateBack()
        }
        function onNavigateForwardRequested() {
            root.navigateForward()
        }
    }

    Connections {
        target: editorController
        function onMediaChanged() {
            if (!root._restoringHistory && root.activeTab === 3 && editorController.mediaId > 0) {
                root.pushHistory(3, editorController.mediaId)
            }
        }
    }

    onClosing: function(close) {
        root.exitEditorFullscreen()
        if (appCore && appCore.windowOpen)
            appCore.rememberWindowPlacement()
        close.accepted = true
        if (appCore && appCore.windowOpen) {
            appCore.requestUiTeardown()
        }
    }

    function switchToTab(idx) {
        root.closeViewer()
        root.exitEditorFullscreen()
        root.activeTab = idx
    }

    function openViewer(mediaId) {
        if (!editorController.openMedia(mediaId))
            return
        root.viewerScreenshot = editorController.isScreenshot
        root.viewerOpen = true
    }

    function openFromHome(mediaId) {
        root.openViewer(mediaId)
        const list = editorController.isScreenshot ? shotModel : clipModel
        list.section = "all"
        list.source = "*"
        list.searchQuery = ""
    }

    // The moment worth keeping is usually at the end of a clip.
    function trimFromHome(mediaId) {
        root.openFromHome(mediaId)
        const length = editorController.durationMs
        if (length > 1000)
            editorController.setTrimRangeMs(Math.round(Math.max(length / 2, length - 15000)), length)
    }

    function closeViewer() {
        if (!root.viewerOpen)
            return
        root.exitEditorFullscreen()
        root.viewerOpen = false
        editorController.closeMedia()
        appCore.requestUiMemoryTrim()
    }

    Shortcut {
        sequences: windowKeys.keys.commands
        enabled: !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: {
            if (commandPalette.visible)
                commandPalette.close()
            else
                commandPalette.open()
        }
    }

    Shortcut {
        sequences: windowKeys.keys.home
        enabled: !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: root.switchToTab(root.homeTab)
    }

    Shortcut {
        sequences: windowKeys.keys.clips
        enabled: !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: root.switchToTab(0)
    }

    Shortcut {
        sequences: windowKeys.keys.screenshots
        enabled: !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: root.switchToTab(1)
    }

    Shortcut {
        sequences: windowKeys.keys.settings
        enabled: !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: root.switchToTab(2)
    }

    Shortcut {
        sequences: ["Escape"]
        enabled: (root.editorFullscreen || root.viewerOpen || root.activeTab === 3) && !root.viewerMarking && !commandPalette.visible && !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: {
            if (root.editorFullscreen) {
                root.toggleEditorFullscreen()
            } else if (root.activeTab === 3) {
                root.closeEditor()
            } else {
                root.closeViewer()
            }
        }
    }

    readonly property bool pageKeys: !appCore.hotkeyCaptureActive && !commandPalette.visible

    component TopTab: Item {
        id: topTab

        property string text: ""
        property bool active: false
        readonly property bool visualFocus: topTab.activeFocus
        readonly property bool windowDragExclude: true
        signal clicked()

        width: tabLabel.implicitWidth
        height: Theme.topBarHeight
        activeFocusOnTab: true
        Keys.onReturnPressed: topTab.clicked()
        Keys.onSpacePressed: topTab.clicked()

        Text {
            id: tabLabel
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: topTab.text
            font.family: Theme.fontSans
            font.pixelSize: 15
            font.weight: topTab.active ? Font.DemiBold : Font.Medium
            color: topTab.active || tabMouse.containsMouse ? Theme.ink : Qt.rgba(1, 1, 1, 0.61)
        }

        Rectangle {
            visible: topTab.active
            y: tabLabel.y + tabLabel.height
            width: parent.width
            height: 3
            color: Theme.primary
        }

        MouseArea {
            id: tabMouse
            anchors.fill: parent
            anchors.leftMargin: -10
            anchors.rightMargin: -10
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: topTab.clicked()
        }
    }

    component ResizeHandle: MouseArea {
        id: resizeHandle

        property int edges: 0

        acceptedButtons: Qt.LeftButton
        onPressed: root.startSystemResize(resizeHandle.edges)
    }

    Item {
        id: pages
        anchors.fill: parent

        Loader {
            anchors.fill: parent
            anchors.topMargin: Theme.topBarHeight
            active: root.activeTab === root.homeTab
            visible: !root.editorFullscreen

            sourceComponent: HomeView {
                viewerOpen: root.viewerOpen
                onOpenRequested: function(mediaId) { root.openFromHome(mediaId) }
                onTrimRequested: function(mediaId) { root.trimFromHome(mediaId) }
                onPageRequested: function(tab) { root.switchToTab(tab) }
            }
        }

        Loader {
            anchors.fill: parent
            anchors.topMargin: Theme.topBarHeight
            active: root.activeTab === 0
            visible: !root.editorFullscreen

            sourceComponent: LibraryView {
                viewerOpen: root.viewerOpen
                shortcutsActive: root.pageKeys
                onOpenRequested: function(mediaId) { root.openViewer(mediaId) }
                onEditRequested: function(mediaId) { root.openInEditor(mediaId) }
            }
        }

        Loader {
            anchors.fill: parent
            anchors.topMargin: Theme.topBarHeight
            active: root.activeTab === 1
            visible: !root.editorFullscreen

            sourceComponent: LibraryView {
                screenshots: true
                viewerOpen: root.viewerOpen
                shortcutsActive: root.pageKeys
                onOpenRequested: function(mediaId) { root.openViewer(mediaId) }
                onEditRequested: function(mediaId) { root.openInEditor(mediaId) }
            }
        }

        Loader {
            anchors.fill: parent
            anchors.topMargin: root.editorFullscreen ? 0 : Theme.topBarHeight
            active: root.viewerOpen && root.viewerPage

            sourceComponent: FocusView {
                screenshots: root.viewerScreenshot
                volume: configManager.playerVolume
                onVolumePicked: function(volume) { configManager.playerVolume = Math.round(volume) }
                fullscreen: root.editorFullscreen
                shortcutsActive: root.pageKeys
                copyLimitMb: root.copyLimitMb
                onCloseRequested: root.closeViewer()
                onEditRequested: function(mediaId) { root.openInEditor(mediaId) }
                onFullscreenRequested: root.toggleEditorFullscreen()
                onCopyLimitPicked: function(megabytes) { root.copyLimitMb = megabytes }
                onMarkingChanged: root.viewerMarking = marking
                Component.onDestruction: root.viewerMarking = false
            }
        }

        Loader {
            id: settingsLoader
            anchors.fill: parent
            anchors.topMargin: Theme.topBarHeight
            active: root.activeTab === 2

            sourceComponent: SettingsView {
                cardRadius: root.cornerRadiusCard
                controlRadius: root.cornerRadiusControl
                Component.onCompleted: category = root.settingsCategory
                onCategoryChanged: root.settingsCategory = category
                onNewsRequested: newsPanel.open()
                onReportRequested: reportPanel.show()
            }
        }

        Loader {
            id: editorLoader
            anchors.fill: parent
            anchors.topMargin: root.editorFullscreen ? 0 : Theme.topBarHeight
            active: root.activeTab === 3

            sourceComponent: EditorView {
                cardRadius: root.cornerRadiusCard
                controlRadius: root.cornerRadiusControl
                isFullscreen: root.editorFullscreen
                onToggleFullscreenRequested: root.toggleEditorFullscreen()
            }
        }
    }

    Rectangle {
        id: customTitleBar
        objectName: "customTitleBar"
        anchors.left: parent.left
        anchors.right: parent.right
        height: Theme.topBarHeight
        visible: !root.editorFullscreen
        color: Theme.canvas

        MouseArea {
            anchors.fill: parent
            enabled: Qt.platform.os !== "windows"
            onDoubleClicked: {
                if (root.visibility === Window.Maximized) {
                    root.showNormal()
                } else {
                    root.showMaximized()
                }
            }

            DragHandler {
                target: null
                onActiveChanged: {
                    if (active)
                        root.startSystemMove()
                }
            }
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 28
            spacing: 0

            StageButton {
                visible: root.activeTab === 3
                Layout.rightMargin: 14
                Layout.leftMargin: -8
                implicitHeight: 32
                glyph: "back"
                tip: qsTr("Geri")
                onClicked: root.closeEditor()
            }

            Row {
                visible: root.activeTab !== 3
                spacing: 26

                TopTab {
                    objectName: "homeTabButton"
                    text: qsTr("Ana sayfa")
                    active: root.activeTab === root.homeTab
                    onClicked: root.switchToTab(root.homeTab)
                }
                TopTab {
                    objectName: "clipsTabButton"
                    text: qsTr("Klipler")
                    active: root.activeTab === 0
                    onClicked: root.switchToTab(0)
                }
                TopTab {
                    objectName: "shotsTabButton"
                    text: qsTr("Görüntüler")
                    active: root.activeTab === 1
                    onClicked: root.switchToTab(1)
                }
                TopTab {
                    objectName: "settingsTabButton"
                    text: qsTr("Ayarlar")
                    active: root.activeTab === 2
                    onClicked: root.switchToTab(2)
                }
            }

            Text {
                textFormat: Text.PlainText
                visible: root.activeTab === 3
                Layout.maximumWidth: 460
                text: editorController.title
                font.family: Theme.fontSans
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: Theme.ink
                elide: Text.ElideRight
            }

            Item {
                Layout.fillWidth: true
            }

            Button {
                id: recordToggleBtn
                objectName: "primaryActionButton"
                visible: root.activeTab !== 3 && root.activeTab !== root.homeTab && appCore.backendAvailable
                implicitHeight: 32
                leftPadding: 11
                rightPadding: 11
                onClicked: appCore.toggleRecording()

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }

                DarkToolTip {
                    targetHovered: recordToggleBtn.hovered
                    text: appCore.recordingActive ? qsTr("Kaydı durdur") : qsTr("Kaydı başlat")
                }

                contentItem: Row {
                    spacing: 9

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 9
                        height: 9
                        radius: appCore.recordingActive ? 1.5 : 4.5
                        color: appCore.recordingActive ? Theme.ink : Theme.statusDanger
                    }

                    Text {
                        textFormat: Text.PlainText
                        anchors.verticalCenter: parent.verticalCenter
                        text: appCore.recordingActive ? qsTr("Durdur") : qsTr("Kayıt")
                        font.family: Theme.fontSans
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }
                }

                background: Rectangle {
                    radius: Theme.pillRadius
                    color: appCore.recordingActive
                        ? Theme.statusErrorBg
                        : (recordToggleBtn.hovered ? Theme.chip : "transparent")
                }
            }

            Button {
                id: replayBtn
                objectName: "replayStatusButton"
                visible: root.activeTab !== 3 && root.activeTab !== root.homeTab && appCore.backendAvailable
                Layout.leftMargin: 14
                Layout.rightMargin: 18
                implicitHeight: 30
                leftPadding: 11
                rightPadding: 11
                onClicked: appCore.replayArmed ? appCore.saveReplayClip() : appCore.toggleReplayArm()

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }

                DarkToolTip {
                    targetHovered: replayBtn.hovered
                    text: appCore.replayArmed ? qsTr("Son anları şimdi kaydet") : qsTr("Anlık tekrarı aç")
                }

                contentItem: Row {
                    spacing: 10

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 8
                        height: 8
                        radius: 4
                        color: appCore.replayArmed ? Theme.primary : Theme.faint
                    }

                    Text {
                        textFormat: Text.PlainText
                        anchors.verticalCenter: parent.verticalCenter
                        text: appCore.replayArmed
                            ? qsTr("Son %1 sn hazır").arg(configManager.currentReplaySec)
                            : qsTr("Anlık tekrar kapalı")
                        font.family: Theme.fontSans
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        color: appCore.replayArmed ? "#FFE48A" : Theme.mute
                    }

                    Text {
                        textFormat: Text.PlainText
                        visible: appCore.replayArmed && text.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        text: appCore.saveReplayShortcut
                        font.family: Theme.fontSans
                        font.pixelSize: 15
                        font.weight: Font.Medium
                        color: Qt.rgba(1.0, 0.894, 0.541, 0.6)
                    }
                }

                background: Rectangle {
                    radius: Theme.pillRadius
                    color: appCore.replayArmed
                        ? Qt.rgba(1.0, 0.847, 0.290, replayBtn.hovered ? 0.22 : 0.12)
                        : (replayBtn.hovered ? Theme.glass : Theme.chip)
                }
            }

            Row {
                spacing: 0
                Layout.fillHeight: true

                Button {
                    id: winMinBtn
                    objectName: "windowMinimizeButton"
                    width: 46
                    height: customTitleBar.height
                    focusPolicy: Qt.NoFocus
                    padding: 0
                    onClicked: root.showMinimized()

                    DarkToolTip {
                        targetHovered: winMinBtn.hovered
                        text: qsTr("Küçült")
                    }

                    contentItem: Item {
                        anchors.fill: parent

                        Rectangle {
                            anchors.centerIn: parent
                            width: 10
                            height: 1.2
                            radius: 0.6
                            color: winMinBtn.hovered ? Theme.ink : Theme.mute
                        }
                    }

                    background: Rectangle {
                        color: winMinBtn.down
                            ? Theme.surfacePressed
                            : (winMinBtn.hovered ? Theme.surfaceElevated : Theme.canvas)

                        Behavior on color {
                            ColorAnimation { duration: Theme.animFast }
                        }
                    }
                }

                Button {
                    id: winMaxBtn
                    objectName: "windowMaximizeButton"
                    width: 46
                    height: customTitleBar.height
                    focusPolicy: Qt.NoFocus
                    padding: 0
                    onClicked: {
                        if (root.visibility === Window.Maximized) {
                            root.showNormal()
                        } else {
                            root.showMaximized()
                        }
                    }

                    DarkToolTip {
                        targetHovered: winMaxBtn.hovered
                        text: root.visibility === Window.Maximized
                            ? qsTr("Önceki boyut")
                            : qsTr("Ekranı kapla")
                    }

                    contentItem: Item {
                        anchors.fill: parent

                        readonly property color iconColor: winMaxBtn.hovered ? Theme.ink : Theme.mute

                        Rectangle {
                            anchors.centerIn: parent
                            visible: root.visibility !== Window.Maximized
                            width: 10
                            height: 10
                            radius: 1.5
                            color: "transparent"
                            border.width: 1.2
                            border.color: parent.iconColor
                            antialiasing: true
                        }

                        Item {
                            anchors.centerIn: parent
                            visible: root.visibility === Window.Maximized
                            width: 10
                            height: 10

                            Rectangle {
                                x: 2
                                y: 0
                                width: 8
                                height: 8
                                radius: 1
                                color: "transparent"
                                border.width: 1.1
                                border.color: winMaxBtn.hovered ? Theme.ink : Theme.mute
                                antialiasing: true
                            }

                            Rectangle {
                                x: 0
                                y: 2
                                width: 8
                                height: 8
                                radius: 1
                                color: winMaxBg.color
                                border.width: 1.1
                                border.color: winMaxBtn.hovered ? Theme.ink : Theme.mute
                                antialiasing: true
                            }
                        }
                    }

                    background: Rectangle {
                        id: winMaxBg
                        color: winMaxBtn.down
                            ? Theme.surfacePressed
                            : (winMaxBtn.hovered ? Theme.surfaceElevated : Theme.canvas)

                        Behavior on color {
                            ColorAnimation { duration: Theme.animFast }
                        }
                    }
                }

                Button {
                    id: winCloseBtn
                    objectName: "windowCloseButton"
                    width: 46
                    height: customTitleBar.height
                    focusPolicy: Qt.NoFocus
                    padding: 0
                    onClicked: root.close()

                    DarkToolTip {
                        targetHovered: winCloseBtn.hovered
                        text: appCore.trayActive ? qsTr("Kapat (Tepsiye küçült)") : qsTr("Kapat")
                    }

                    contentItem: Item {
                        anchors.fill: parent

                        readonly property color closeTint: (winCloseBtn.hovered || winCloseBtn.down)
                            ? "#FFFFFF"
                            : Theme.mute

                        Rectangle {
                            anchors.centerIn: parent
                            width: 12
                            height: 1.3
                            radius: 0.65
                            rotation: 45
                            antialiasing: true
                            color: parent.closeTint
                        }

                        Rectangle {
                            anchors.centerIn: parent
                            width: 12
                            height: 1.3
                            radius: 0.65
                            rotation: -45
                            antialiasing: true
                            color: parent.closeTint
                        }
                    }

                    background: Rectangle {
                        color: winCloseBtn.down
                            ? "#B80E1C"
                            : (winCloseBtn.hovered ? "#E81123" : Theme.canvas)

                        Behavior on color {
                            ColorAnimation { duration: Theme.animFast }
                        }
                    }
                }
            }
        }
    }

    IntroPanel {
        objectName: "introPanel"
        visible: appCore.introPending
    }

    NewsPanel {
        id: newsPanel
        objectName: "newsPanel"
        Component.onCompleted: if (appCore.newsPending) newsPanel.open()
        onClosed: if (appCore.newsPending) appCore.finishNews()
    }

    ReportPanel {
        id: reportPanel
        objectName: "reportPanel"
    }

    CommandPalette {
        id: commandPalette
        objectName: "commandPaletteOverlay"
        cardRadius: root.cornerRadiusCard
        controlRadius: root.cornerRadiusControl
        onNavigateTab: function(tabIndex) {
            root.switchToTab(tabIndex)
        }
        onOpenSettings: function(category) {
            root.settingsCategory = category
            root.switchToTab(2)
        }
    }

    // Covers the jump while the window changes its size.
    Rectangle {
        id: fullscreenCover
        z: 85
        anchors.fill: parent
        color: "#000000"
        opacity: 0
        visible: opacity > 0

        SequentialAnimation {
            id: fullscreenFade
            NumberAnimation { target: fullscreenCover; property: "opacity"; to: 1; duration: 130; easing.type: Easing.OutQuad }
            ScriptAction {
                script: root.editorFullscreen ? root.exitEditorFullscreen() : root.enterEditorFullscreen()
            }
            PauseAnimation { duration: 90 }
            NumberAnimation { target: fullscreenCover; property: "opacity"; to: 0; duration: 220; easing.type: Easing.InOutQuad }
        }
    }

    OsdToast {
        z: 90
        topInset: root.editorFullscreen ? 0 : Theme.topBarHeight
    }

    Rectangle {
        id: focusRing

        readonly property Item target: {
            var item = root.activeFocusItem
            return (item && item.visualFocus === true) ? item : null
        }

        parent: focusRing.target ? focusRing.target : root.contentItem
        visible: focusRing.target !== null
        anchors.fill: parent
        anchors.margins: -3
        z: 1000
        color: "transparent"
        border.width: 2
        border.color: Theme.ink
        radius: {
            var t = focusRing.target
            if (!t)
                return 0
            if (t.background && t.background.radius !== undefined)
                return t.background.radius + 3
            return t.radius !== undefined ? t.radius + 3 : 6
        }
    }

    Item {
        id: windowResizeHandles
        anchors.fill: parent
        z: 100
        visible: Qt.platform.os !== "windows" && root.visibility === Window.Windowed

        readonly property int edgeThickness: 6
        readonly property int cornerSize: 12

        ResizeHandle {
            edges: Qt.LeftEdge
            cursorShape: Qt.SizeHorCursor
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: windowResizeHandles.cornerSize
            anchors.bottomMargin: windowResizeHandles.cornerSize
            width: windowResizeHandles.edgeThickness
        }

        ResizeHandle {
            edges: Qt.RightEdge
            cursorShape: Qt.SizeHorCursor
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: windowResizeHandles.cornerSize
            anchors.bottomMargin: windowResizeHandles.cornerSize
            width: windowResizeHandles.edgeThickness
        }

        ResizeHandle {
            edges: Qt.TopEdge
            cursorShape: Qt.SizeVerCursor
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: windowResizeHandles.cornerSize
            anchors.rightMargin: windowResizeHandles.cornerSize
            height: windowResizeHandles.edgeThickness
        }

        ResizeHandle {
            edges: Qt.BottomEdge
            cursorShape: Qt.SizeVerCursor
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: windowResizeHandles.cornerSize
            anchors.rightMargin: windowResizeHandles.cornerSize
            height: windowResizeHandles.edgeThickness
        }

        ResizeHandle {
            edges: Qt.TopEdge | Qt.LeftEdge
            cursorShape: Qt.SizeFDiagCursor
            anchors.top: parent.top
            anchors.left: parent.left
            width: windowResizeHandles.cornerSize
            height: windowResizeHandles.cornerSize
        }

        ResizeHandle {
            edges: Qt.TopEdge | Qt.RightEdge
            cursorShape: Qt.SizeBDiagCursor
            anchors.top: parent.top
            anchors.right: parent.right
            width: windowResizeHandles.cornerSize
            height: windowResizeHandles.cornerSize
        }

        ResizeHandle {
            edges: Qt.BottomEdge | Qt.LeftEdge
            cursorShape: Qt.SizeBDiagCursor
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            width: windowResizeHandles.cornerSize
            height: windowResizeHandles.cornerSize
        }

        ResizeHandle {
            edges: Qt.BottomEdge | Qt.RightEdge
            cursorShape: Qt.SizeFDiagCursor
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            width: windowResizeHandles.cornerSize
            height: windowResizeHandles.cornerSize
        }
    }
}
