pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ClipStudio.UI

ApplicationWindow {
    id: root

    property int activeTab: 0
    property int previousTab: 1
    property bool editorFullscreen: false
    property int _preFullscreenVisibility: Window.Windowed
    property var navHistory: [{ tab: 0, mediaId: 0 }]
    property int navIndex: 0
    property bool _restoringHistory: false
    readonly property bool canNavigateBack: navIndex > 0 || activeTab === 4
    readonly property bool canNavigateForward: navIndex < (navHistory.length - 1)

    readonly property int cornerRadiusCard: Theme.cardRadius(configManager.cornerRadiusPreset)
    readonly property int cornerRadiusControl: Theme.controlRadius(configManager.cornerRadiusPreset)
    readonly property int contentPadding: Theme.sectionPadding(configManager.densityPreset)
    readonly property int rowMinHeight: configManager.densityPreset === "compact" ? 48 : 58
    readonly property int buttonHeight: Theme.controlHeight(configManager.densityPreset)

    readonly property color activeStatusColor: {
        if (appCore.statusKind === "recording")
            return Theme.statusDanger
        if (appCore.statusKind === "recovering")
            return Theme.statusWarning
        if (appCore.statusKind === "armed")
            return Theme.statusInfo
        return Theme.statusReady
    }

    function openCommandPalette() {
        commandPalette.open()
    }

    function enterEditorFullscreen() {
        if (root.activeTab !== 4 || root.editorFullscreen) {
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
        if (root.editorFullscreen) {
            root.exitEditorFullscreen()
        } else {
            root.enterEditorFullscreen()
        }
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
        if (root.editorFullscreen && entry.tab !== 4) {
            root.exitEditorFullscreen()
        }
        if (entry.tab === 4 && entry.mediaId > 0) {
            if (editorController.openMedia(entry.mediaId)) {
                if (root.activeTab !== 4) {
                    root.previousTab = root.activeTab
                }
                root.activeTab = 4
            } else {
                editorController.closeMedia()
                root.activeTab = 1
            }
        } else {
            if (root.activeTab === 4) {
                editorController.closeMedia()
            }
            root.activeTab = entry.tab
        }
        root._restoringHistory = false
    }

    function navigateBack() {
        if (root.editorFullscreen) {
            root.exitEditorFullscreen()
            return
        }
        if (root.navIndex > 0) {
            root.navIndex = root.navIndex - 1
            root.applyHistoryEntry(root.navHistory[root.navIndex])
            return
        }
        if (root.activeTab === 4) {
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
        if (editorController.openMedia(mediaId)) {
            if (root.activeTab !== 4) {
                root.previousTab = root.activeTab
            }
            root.activeTab = 4
            root.pushHistory(4, mediaId)
        }
    }

    function closeEditor() {
        root.exitEditorFullscreen()
        editorController.closeMedia()
        root.activeTab = root.previousTab
    }

    objectName: "mainWindow"
    visible: true
    flags: Qt.Window | Qt.FramelessWindowHint
    onActiveTabChanged: {
        if (root.activeTab !== 4 && root.editorFullscreen) {
            root.exitEditorFullscreen()
        }
        if (!root._restoringHistory && root.activeTab !== 4) {
            root.pushHistory(root.activeTab, 0)
        }
        if (appCore && appCore.hotkeyCaptureActive) {
            appCore.cancelHotkeyCapture()
        }
        if (root.activeTab === 2 && appCore) {
            appCore.refreshAudioSources()
        }
        if (appCore) {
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
    title: "ClipStudio"

    Component.onCompleted: Theme.fontSans = configManager.fontFamily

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
            if (!root._restoringHistory && root.activeTab === 4 && editorController.mediaId > 0) {
                root.pushHistory(4, editorController.mediaId)
            }
        }
    }

    onClosing: function(close) {
        root.exitEditorFullscreen()
        if (appCore && appCore.windowOpen && visibility === Window.Windowed) {
            configManager.setWindowSize(width, height)
        }
        close.accepted = true
        if (appCore && appCore.windowOpen) {
            appCore.requestUiTeardown()
        }
    }

    function switchToTab(idx) {
        root.exitEditorFullscreen()
        if (root.activeTab === 4) {
            editorController.closeMedia()
        }
        root.activeTab = idx
    }

    Shortcut {
        sequences: ["Ctrl+K"]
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
        sequences: ["Ctrl+1"]
        enabled: !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: root.switchToTab(0)
    }

    Shortcut {
        sequences: ["Ctrl+2"]
        enabled: !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: root.switchToTab(1)
    }

    Shortcut {
        sequences: ["Ctrl+3"]
        enabled: !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: root.switchToTab(2)
    }

    Shortcut {
        sequences: ["Ctrl+4"]
        enabled: !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: root.switchToTab(3)
    }

    Shortcut {
        sequences: ["Escape"]
        enabled: (root.editorFullscreen || root.activeTab === 4) && !commandPalette.visible && !appCore.hotkeyCaptureActive
        context: Qt.WindowShortcut
        onActivated: {
            if (root.editorFullscreen) {
                root.exitEditorFullscreen()
            } else {
                root.closeEditor()
            }
        }
    }

    component NavGlyph: Item {
        id: glyph

        property string kind: "home"
        property color tint: Theme.mute

        width: 16
        height: 16

        Item {
            anchors.fill: parent
            visible: glyph.kind === "home"

            Rectangle { x: 1; y: 1; width: 6; height: 6; radius: 1.5; color: glyph.tint }
            Rectangle { x: 9; y: 1; width: 6; height: 6; radius: 1.5; color: glyph.tint }
            Rectangle { x: 1; y: 9; width: 6; height: 6; radius: 1.5; color: glyph.tint }
            Rectangle { x: 9; y: 9; width: 6; height: 6; radius: 1.5; color: glyph.tint }
        }

        Item {
            anchors.fill: parent
            visible: glyph.kind === "library"

            Rectangle { x: 1; y: 2; width: 3; height: 12; radius: 1; color: glyph.tint }
            Rectangle { x: 6; y: 4; width: 3; height: 10; radius: 1; color: glyph.tint }
            Rectangle { x: 11; y: 1; width: 3; height: 13; radius: 1; color: glyph.tint }
        }

        Rectangle {
            anchors.centerIn: parent
            visible: glyph.kind === "capture"
            width: 14
            height: 14
            radius: 7
            color: "transparent"
            border.width: 2
            border.color: glyph.tint

            Rectangle {
                anchors.centerIn: parent
                width: 6
                height: 6
                radius: 3
                color: glyph.tint
            }
        }

        Item {
            anchors.fill: parent
            visible: glyph.kind === "settings"

            Rectangle { x: 1; y: 4; width: 14; height: 2; radius: 1; color: glyph.tint }
            Rectangle { x: 4; y: 2; width: 4; height: 6; radius: 2; color: glyph.tint }
            Rectangle { x: 1; y: 11; width: 14; height: 2; radius: 1; color: glyph.tint }
            Rectangle { x: 9; y: 9; width: 4; height: 6; radius: 2; color: glyph.tint }
        }
    }

    component SidebarNavItem: Rectangle {
        id: navBtn

        property string text: ""
        property string glyphKind: "home"
        property bool active: false
        signal clicked()
        readonly property bool visualFocus: navBtn.activeFocus

        activeFocusOnTab: true
        Keys.onReturnPressed: navBtn.clicked()
        Keys.onEnterPressed: navBtn.clicked()
        Keys.onSpacePressed: navBtn.clicked()

        Layout.fillWidth: true
        implicitHeight: 42
        radius: 6
        color: navBtn.active
            ? Theme.surfaceRaised
            : (navMouse.containsMouse ? Theme.surfaceElevated : "transparent")

        Behavior on color {
            ColorAnimation { duration: Theme.animFast }
        }

        Rectangle {
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            width: 3
            height: 22
            radius: 1.5
            visible: navBtn.active
            color: Theme.primary
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 14
            anchors.rightMargin: 12
            spacing: 12

            NavGlyph {
                kind: navBtn.glyphKind
                tint: navBtn.active
                    ? Theme.primary
                    : (navMouse.containsMouse ? Theme.ink : Theme.mute)
            }

            Text {
                Layout.fillWidth: true
                text: navBtn.text
                font.family: Theme.fontSans
                font.pixelSize: 14
                font.weight: navBtn.active ? Font.Bold : Font.Medium
                color: navBtn.active ? Theme.ink : (navMouse.containsMouse ? Theme.ink : Theme.mute)
                elide: Text.ElideRight
            }
        }

        MouseArea {
            id: navMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: navBtn.clicked()
        }
    }

    component PillGhostButton: Button {
        id: ghostBtn

        implicitHeight: 32
        leftPadding: 14
        rightPadding: 14

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }

        contentItem: Text {
            text: ghostBtn.text
            font.family: Theme.fontSans
            font.pixelSize: 12
            font.weight: Font.Bold
            color: ghostBtn.hovered ? Theme.ink : Theme.mute
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            radius: Theme.pillRadius
            color: ghostBtn.down
                ? Theme.surfacePressed
                : (ghostBtn.hovered ? Theme.surfaceRaised : Theme.surfaceElevated)

            Behavior on color {
                ColorAnimation { duration: Theme.animFast }
            }
        }
    }

    component HistoryButton: Button {
        id: histBtn

        property bool forward: false
        property string tipText: ""

        width: 28
        height: 28
        padding: 0
        focusPolicy: Qt.NoFocus

        HoverHandler {
            cursorShape: histBtn.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        DarkToolTip {
            targetHovered: histBtn.hovered
            text: histBtn.tipText
        }

        contentItem: Item {
            Canvas {
                id: chevron

                readonly property color tint: !histBtn.enabled
                    ? "#4E4E4E"
                    : (histBtn.hovered ? Theme.ink : Theme.mute)

                anchors.centerIn: parent
                width: 12
                height: 12
                rotation: histBtn.forward ? 180 : 0
                onTintChanged: requestPaint()
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    ctx.strokeStyle = String(tint)
                    ctx.lineWidth = 1.8
                    ctx.lineCap = "round"
                    ctx.lineJoin = "round"
                    ctx.beginPath()
                    ctx.moveTo(8.0, 2.5)
                    ctx.lineTo(3.5, 6.0)
                    ctx.lineTo(8.0, 9.5)
                    ctx.stroke()
                }
            }
        }

        background: Rectangle {
            radius: 14
            color: histBtn.enabled && histBtn.down
                ? Theme.surfacePressed
                : (histBtn.enabled && histBtn.hovered ? Theme.surfaceRaised : Theme.surfaceCard)
        }
    }

    component ResizeHandle: MouseArea {
        id: resizeHandle

        property int edges: 0

        acceptedButtons: Qt.LeftButton
        onPressed: root.startSystemResize(resizeHandle.edges)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            id: customTitleBar
            objectName: "customTitleBar"
            visible: !root.editorFullscreen
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.topBarHeight

            MouseArea {
                anchors.fill: parent
                z: -1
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
                anchors.leftMargin: 10
                anchors.rightMargin: 0
                spacing: 8

                Row {
                    spacing: 4
                    Layout.alignment: Qt.AlignVCenter

                    HistoryButton {
                        objectName: "navBackButton"
                        enabled: root.canNavigateBack
                        tipText: qsTr("Geri (Fare Geri Tuşu)")
                        onClicked: root.navigateBack()
                    }

                    HistoryButton {
                        objectName: "navForwardButton"
                        forward: true
                        enabled: root.canNavigateForward
                        tipText: qsTr("İleri (Fare İleri Tuşu)")
                        onClicked: root.navigateForward()
                    }
                }

                Button {
                    id: topCommandBtn
                    objectName: "commandPaletteButton"
                    visible: root.activeTab !== 4
                    clip: true
                    Layout.minimumWidth: 185
                    Layout.preferredWidth: Math.min(280, Math.max(195, root.width - 690))
                    implicitHeight: 32
                    padding: 0
                    onClicked: commandPalette.open()

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }

                    contentItem: RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 8
                        spacing: 8

                        Item {
                            Layout.preferredWidth: 14
                            Layout.preferredHeight: 14

                            Rectangle {
                                x: 1
                                y: 1
                                width: 9
                                height: 9
                                radius: 4.5
                                color: "transparent"
                                border.width: 1.5
                                border.color: topCommandBtn.hovered ? Theme.ink : Theme.mute
                            }
                            Rectangle {
                                x: 8.5
                                y: 10
                                width: 5
                                height: 1.5
                                radius: 0.75
                                color: topCommandBtn.hovered ? Theme.ink : Theme.mute
                                rotation: 45
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: qsTr("Ara veya komut çalıştır...")
                            font.family: Theme.fontSans
                            font.pixelSize: 12
                            color: topCommandBtn.hovered ? Theme.ink : Theme.mute
                            elide: Text.ElideRight
                        }

                        Rectangle {
                            Layout.preferredWidth: kbdText.implicitWidth + 12
                            Layout.minimumWidth: kbdText.implicitWidth + 12
                            Layout.preferredHeight: 20
                            Layout.alignment: Qt.AlignVCenter
                            radius: 6
                            color: Theme.surfaceRaised

                            Text {
                                id: kbdText
                                anchors.centerIn: parent
                                text: "Ctrl+K"
                                font: appCore.monoFont(10)
                                color: Theme.mute
                            }
                        }
                    }

                    background: Rectangle {
                        radius: Theme.pillRadius
                        color: topCommandBtn.down
                            ? Theme.surfacePressed
                            : (topCommandBtn.hovered ? Theme.surfaceHover : Theme.surfaceCard)
                        border.width: Theme.borderWidth
                        border.color: Theme.hairline

                        Behavior on color {
                            ColorAnimation { duration: Theme.animFast }
                        }
                    }
                }

                RowLayout {
                    visible: root.activeTab === 4
                    spacing: 10

                    Text {
                        text: editorController.fileName
                        font.family: Theme.fontSans
                        font.pixelSize: 14
                        font.weight: Font.Bold
                        color: Theme.ink
                        elide: Text.ElideMiddle
                        Layout.maximumWidth: 460
                    }
                }

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                }

                Button {
                    id: saveReplayBtn
                    visible: root.activeTab !== 4 && appCore.backendAvailable && appCore.replayArmed
                    implicitHeight: 30
                    leftPadding: 12
                    rightPadding: 12
                    onClicked: appCore.saveReplayClip()

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }

                    DarkToolTip {
                        targetHovered: saveReplayBtn.hovered
                        text: qsTr("Son Anları Kaydet (%1)").arg(appCore.saveReplayShortcut)
                    }

                    contentItem: RowLayout {
                        spacing: 6

                        Rectangle {
                            Layout.preferredWidth: 7
                            Layout.preferredHeight: 7
                            radius: 3.5
                            color: Theme.primary
                        }

                        Text {
                            text: qsTr("Klibi Kaydet")
                            font.family: Theme.fontSans
                            font.pixelSize: 12
                            font.weight: Font.Bold
                            color: Theme.ink
                        }
                    }

                    background: Rectangle {
                        radius: Theme.pillRadius
                        color: saveReplayBtn.down
                            ? Theme.surfacePressed
                            : (saveReplayBtn.hovered ? Theme.surfaceRaised : Theme.primarySubtle)
                        border.width: Theme.borderWidth
                        border.color: Qt.rgba(0.118, 0.843, 0.376, 0.36)

                        Behavior on color {
                            ColorAnimation { duration: Theme.animFast }
                        }
                    }
                }

                Button {
                    id: recordToggleBtn
                    objectName: "primaryActionButton"
                    visible: root.activeTab !== 4 && appCore.backendAvailable
                    implicitHeight: 30
                    leftPadding: 12
                    rightPadding: 13
                    onClicked: appCore.toggleRecording()

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }

                    contentItem: RowLayout {
                        spacing: 7

                        Rectangle {
                            Layout.preferredWidth: 8
                            Layout.preferredHeight: 8
                            radius: appCore.recordingActive ? 1.5 : 4
                            color: appCore.recordingActive ? Theme.ink : Theme.statusDanger
                        }

                        Text {
                            text: appCore.recordingActive ? qsTr("Kaydı Durdur") : qsTr("Kaydı Başlat")
                            font.family: Theme.fontSans
                            font.pixelSize: 12
                            font.weight: Font.Bold
                            color: Theme.ink
                        }
                    }

                    background: Rectangle {
                        radius: Theme.pillRadius
                        color: appCore.recordingActive
                            ? Theme.statusErrorBg
                            : (recordToggleBtn.down
                                ? Theme.surfacePressed
                                : (recordToggleBtn.hovered ? Theme.surfaceHover : Theme.surfaceCard))
                        border.width: Theme.borderWidth
                        border.color: appCore.recordingActive ? Theme.statusDanger : Theme.hairline

                        Behavior on color {
                            ColorAnimation { duration: Theme.animFast }
                        }
                    }
                }

                Rectangle {
                    visible: saveReplayBtn.visible || recordToggleBtn.visible
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: 16
                    Layout.leftMargin: 4
                    Layout.rightMargin: 2
                    color: Theme.hairline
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
                            text: qsTr("Kapat (Tepsiye küçült)")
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

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: root.editorFullscreen ? 0 : 8
            Layout.rightMargin: root.editorFullscreen ? 0 : 8
            Layout.bottomMargin: root.editorFullscreen ? 0 : 8
            Layout.topMargin: 0
            spacing: root.editorFullscreen ? 0 : 8

            Rectangle {
                visible: root.activeTab !== 4
                Layout.preferredWidth: Theme.sidebarWidth
                Layout.fillHeight: true
                radius: root.cornerRadiusCard
                color: Theme.surface
                clip: true

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 6

                    SidebarNavItem {
                        objectName: "homeTabButton"
                        text: qsTr("Ana Sayfa")
                        glyphKind: "home"
                        active: root.activeTab === 0
                        onClicked: root.activeTab = 0
                    }

                    SidebarNavItem {
                        objectName: "libraryTabButton"
                        text: qsTr("Kütüphane")
                        glyphKind: "library"
                        active: root.activeTab === 1
                        onClicked: root.activeTab = 1
                    }

                    SidebarNavItem {
                        objectName: "captureTabButton"
                        text: qsTr("Yakalama ve Ses")
                        glyphKind: "capture"
                        active: root.activeTab === 2
                        onClicked: root.activeTab = 2
                    }

                    SidebarNavItem {
                        objectName: "settingsTabButton"
                        text: qsTr("Ayarlar")
                        glyphKind: "settings"
                        active: root.activeTab === 3
                        onClicked: root.activeTab = 3
                    }

                    Item {
                        Layout.fillHeight: true
                    }

                    Rectangle {
                        id: sideUtilCard
                        Layout.fillWidth: true
                        implicitHeight: sideUtilCol.implicitHeight + 24
                        radius: root.cornerRadiusCard
                        color: Theme.surfaceCard

                        readonly property real quotaFraction: (configManager.quotaEnabled && configManager.quotaMaxGb > 0)
                            ? Math.min(1.0, libraryModel.totalSizeBytes / (configManager.quotaMaxGb * 1073741824.0))
                            : 0.0

                        ColumnLayout {
                            id: sideUtilCol
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 8

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                Text {
                                    Layout.fillWidth: true
                                    text: (configManager.quotaEnabled && configManager.quotaMaxGb > 0)
                                        ? qsTr("Depolama Kotası")
                                        : qsTr("%1 öğe · %2").arg(libraryModel.totalCount).arg(libraryModel.formattedTotalSize)
                                    font.family: Theme.fontSans
                                    font.pixelSize: 12
                                    font.weight: Font.Bold
                                    color: Theme.ink
                                    elide: Text.ElideRight
                                }
                            }

                            Text {
                                Layout.fillWidth: true
                                text: (configManager.quotaEnabled && configManager.quotaMaxGb > 0)
                                    ? qsTr("%1 / %2 GB").arg(libraryModel.formattedTotalSize).arg(configManager.quotaMaxGb)
                                    : qsTr("Boş: %1").arg(appCore.captureDriveFreeText)
                                font.family: Theme.fontSans
                                font.pixelSize: 11
                                color: Theme.mute
                                elide: Text.ElideRight
                            }

                            Rectangle {
                                visible: configManager.quotaEnabled && configManager.quotaMaxGb > 0
                                Layout.fillWidth: true
                                Layout.preferredHeight: 4
                                radius: 2
                                color: Theme.hairlineStrong

                                Rectangle {
                                    width: parent.width * Math.max(sideUtilCard.quotaFraction, libraryModel.totalSizeBytes > 0 ? 0.04 : 0.0)
                                    height: parent.height
                                    radius: 2
                                    color: sideUtilCard.quotaFraction >= 0.85 ? Theme.statusWarning : Theme.primary
                                }
                            }

                            PillGhostButton {
                                id: trayMinBtn
                                Layout.fillWidth: true
                                implicitHeight: 30
                                text: qsTr("Tepsiye Küçült")
                                onClicked: appCore.requestUiTeardown()

                                DarkToolTip {
                                    targetHovered: trayMinBtn.hovered
                                    preferAbove: true
                                    text: qsTr("Pencereyi kapatır ve düşük bellekli bekleme moduna geçer")
                                }
                            }
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: root.editorFullscreen ? 0 : root.cornerRadiusCard
                color: Theme.surface
                clip: true

                StackLayout {
                    anchors.fill: parent
                    currentIndex: root.activeTab

                    Loader {
                        id: homeTabLoader
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        asynchronous: false
                        active: root.activeTab === 0

                        sourceComponent: HomeView {
                            anchors.fill: parent
                            cardRadius: root.cornerRadiusCard
                            controlRadius: root.cornerRadiusControl
                            contentPadding: root.contentPadding
                            onOpenLibraryRequested: root.activeTab = 1
                            onOpenSettingsRequested: root.activeTab = 3
                            onOpenMediaRequested: function(mediaId) {
                                root.openInEditor(mediaId)
                            }
                        }
                    }

                    Loader {
                        id: libraryTabLoader
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        asynchronous: false
                        active: root.activeTab === 1

                        sourceComponent: LibraryView {
                            anchors.fill: parent
                            cardRadius: root.cornerRadiusCard
                            controlRadius: root.cornerRadiusControl
                            contentPadding: root.contentPadding
                            onOpenMediaRequested: function(mediaId) {
                                root.openInEditor(mediaId)
                            }
                        }
                    }

                    Loader {
                        id: captureTabLoader
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        asynchronous: false
                        active: root.activeTab === 2

                        sourceComponent: CaptureView {
                            anchors.fill: parent
                            cardRadius: root.cornerRadiusCard
                            controlRadius: root.cornerRadiusControl
                            contentPadding: root.contentPadding
                            rowMinHeight: root.rowMinHeight
                        }
                    }

                    Loader {
                        id: settingsTabLoader
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        asynchronous: false
                        active: root.activeTab === 3

                        sourceComponent: SettingsView {
                            anchors.fill: parent
                            cardRadius: root.cornerRadiusCard
                            controlRadius: root.cornerRadiusControl
                            contentPadding: root.contentPadding
                            rowMinHeight: root.rowMinHeight
                        }
                    }

                    Loader {
                        id: editorTabLoader
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        asynchronous: false
                        active: root.activeTab === 4

                        sourceComponent: EditorView {
                            anchors.fill: parent
                            cardRadius: root.cornerRadiusCard
                            controlRadius: root.cornerRadiusControl
                            isFullscreen: root.editorFullscreen
                            onToggleFullscreenRequested: root.toggleEditorFullscreen()
                        }
                    }
                }
            }
        }
    }

    CommandPalette {
        id: commandPalette
        objectName: "commandPaletteOverlay"
        cardRadius: root.cornerRadiusCard
        controlRadius: root.cornerRadiusControl
        onNavigateTab: function(tabIndex) {
            root.switchToTab(tabIndex)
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
