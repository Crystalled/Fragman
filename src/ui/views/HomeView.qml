pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import Fragman.UI

// Answers two questions at a glance: is recording ready, and what was captured last.
Item {
    id: view

    property bool viewerOpen: false
    property int sessionIndex: 0
    property real copiedId: 0
    property real savedId: 0
    readonly property int sideMargin: 28
    readonly property real innerWidth: Math.max(100, view.width - view.sideMargin * 2)
    // The pictures only grow with the height, a low window leaves room for the side column earlier.
    readonly property real tallest: Math.max(320, (view.height - 344) * 16 / 9)
    readonly property bool alone: !view.session || view.session.clips.length < 2
    readonly property bool wide: view.width >= 1220 || (view.alone && view.innerWidth - view.tallest >= 248)
    readonly property bool roomy: view.width >= 1160
    readonly property bool armed: appCore.replayArmed

    readonly property var sessions: {
        const revision = libraryModel.layoutRevision
        return libraryModel.sessions(5)
    }
    readonly property var session: view.sessions[Math.min(view.sessionIndex, view.sessions.length - 1)] || null
    readonly property var clips: {
        const revision = libraryModel.revision
        return view.session ? view.session.clips.slice(0, 1 + middle.rows).map(id => libraryModel.itemAt(libraryModel.rowOf(id))) : []
    }
    readonly property var latest: view.clips.length > 0 ? view.clips[0] : null

    signal openRequested(real mediaId)
    signal trimRequested(real mediaId)
    signal pageRequested(int tab)

    onViewerOpenChanged: if (!view.viewerOpen) view.forceActiveFocus()
    Component.onCompleted: view.forceActiveFocus()

    Connections {
        target: clipMedia
        function onCopied(mediaId) {
            view.copiedId = mediaId
            copiedTimer.restart()
        }
        function onCopySaved(mediaId) {
            view.savedId = mediaId
            savedTimer.restart()
        }
    }

    Timer {
        id: copiedTimer
        interval: 1800
        onTriggered: view.copiedId = 0
    }

    Timer {
        id: savedTimer
        interval: 1800
        onTriggered: view.savedId = 0
    }

    function remove(mediaId) {
        const run = function() { libraryModel.deleteItem(mediaId, true) }
        if (configManager.confirmBeforeDelete)
            confirmPanel.ask(1, false, run)
        else
            run()
    }

    component Heading: Text {
        textFormat: Text.PlainText
        font: appCore.titleFont(28)
        color: Theme.ink
    }

    component Note: Text {
        textFormat: Text.PlainText
        font.family: Theme.fontSans
        font.pixelSize: 14
        color: Theme.faint
        elide: Text.ElideRight
    }

    function clipCount(count) {
        return count === 1 ? qsTr("1 klip") : qsTr("%1 klip").arg(count)
    }

    component Picture: Item {
        id: picture

        property var item: null
        property int badgeSize: 16
        property url sharper: ""
        readonly property bool hovered: pictureMouse.containsMouse

        signal clicked()

        Rectangle {
            anchors.fill: parent
            radius: Theme.pillRadius
            color: Theme.surfaceCard
        }
        Image {
            anchors.fill: parent
            visible: sharperImage.status !== Image.Ready
            source: picture.item ? picture.item.thumbnailUrl || "" : ""
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
        }
        Image {
            id: sharperImage
            anchors.fill: parent
            source: picture.sharper
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            mipmap: true
            cache: false
        }
        FileDrag {
            enabled: picture.item !== null
            onStarted: clipMedia.dragOut([picture.item.mediaId])
        }
        Rectangle {
            visible: durationText.text.length > 0
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 6
            width: durationText.implicitWidth + 10
            height: durationText.implicitHeight + 2
            radius: 3
            color: Qt.rgba(0.027, 0.027, 0.031, 0.8)

            Text {
                id: durationText
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: picture.item ? picture.item.duration || "" : ""
                font: appCore.titleFont(picture.badgeSize)
                color: Theme.ink
            }
        }
        Rectangle {
            visible: picture.hovered
            anchors.fill: parent
            anchors.margins: -2
            radius: Theme.pillRadius + 2
            color: "transparent"
            border.width: 2
            border.color: Theme.ink
        }
        MouseArea {
            id: pictureMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: picture.clicked()
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.canvas
    }

    Flickable {
        id: page
        objectName: "homePage"
        anchors.fill: parent
        enabled: !view.viewerOpen
        contentWidth: width
        contentHeight: content.height + 34
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        ScrollBar.vertical: DarkScrollBar {}

        SmoothWheelHandler {
            flickable: page
            pixelsPerNotch: 170
        }

        Column {
            id: content
            x: view.sideMargin
            y: 14
            width: view.innerWidth
            spacing: 22

            Item {
                width: parent.width
                height: 70

                Column {
                    anchors.verticalCenter: buttons.verticalCenter
                    width: Math.max(0, buttons.x - 20)
                    spacing: 6

                    Row {
                        spacing: 12

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 12
                            height: 12
                            radius: 6
                            color: view.armed ? Theme.primary : Theme.surfacePressed
                        }
                        Text {
                            textFormat: Text.PlainText
                            objectName: "homeStatus"
                            text: !appCore.backendAvailable
                                ? qsTr("Kayıt kullanılamıyor")
                                : (view.armed ? qsTr("Anlık tekrar açık") : qsTr("Anlık tekrar kapalı"))
                            font: appCore.titleFont(view.roomy ? 38 : 32)
                            color: Theme.ink
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: view.armed
                        width: parent.width
                        text: appCore.saveReplayShortcut.length > 0
                            ? qsTr("Son %1 saniye hazır. Oyundayken %2 ile kaydet.")
                                .arg(configManager.currentReplaySec).arg(appCore.saveReplayShortcut)
                            : qsTr("Son %1 saniye hazır. Kaydetmek için ayarlardan bir kısayol seç.")
                                .arg(configManager.currentReplaySec)
                        font.family: Theme.fontSans
                        font.pixelSize: 15
                        color: Theme.mute
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                }

                Row {
                    id: buttons
                    visible: appCore.backendAvailable
                    anchors.right: parent.right
                    y: 14
                    spacing: 8

                    SoundButton {
                        objectName: "homeSoundButton"
                        compact: view.width < 960
                        visible: view.armed || appCore.recordingActive
                        measuring: !view.viewerOpen && !appCore.gameActive
                            && view.Window.visibility !== Window.Minimized && view.Window.visibility !== Window.Hidden
                    }
                    StageButton {
                        objectName: "homeRecordButton"
                        danger: appCore.recordingActive
                        glyph: "record"
                        text: appCore.recordingActive ? qsTr("Kaydı durdur") : qsTr("Kaydı başlat")
                        onClicked: appCore.toggleRecording()
                    }
                    StageButton {
                        objectName: "homeReplayButton"
                        primary: !view.armed
                        text: view.armed ? qsTr("Tekrarı kapat") : qsTr("Tekrarı aç")
                        onClicked: appCore.toggleReplayArm()
                    }
                    StageButton {
                        visible: view.armed
                        glyph: "clip"
                        text: qsTr("Son %1 sn’yi kaydet").arg(configManager.currentReplaySec)
                        onClicked: appCore.saveReplayClip()
                    }
                }
            }

            Item {
                id: middle

                readonly property real sideWidth: view.wide ? 220 : 0
                readonly property real mainWidth: middle.width - (view.wide ? middle.sideWidth + 28 : 0)
                readonly property int rows: Math.max(1, Math.min(3, Math.floor((middle.heroHeight + 12) / 90)))
                readonly property real heroWidth: Math.round(Math.min(
                    middle.mainWidth * (view.alone ? 1 : (view.roomy ? 0.58 : 0.54)),
                    view.tallest))
                readonly property real heroHeight: Math.round(middle.heroWidth * 9 / 16)

                width: parent.width
                height: view.latest ? sessionHead.height + 10 + middle.heroHeight + 52 : 120

                Row {
                    id: sessionHead
                    spacing: 12

                    Heading {
                        id: sessionTitle
                        text: !view.session
                            ? qsTr("Henüz klip yok")
                            : (view.sessionIndex === 0 ? qsTr("Son oturum") : view.session.day)
                    }
                    Note {
                        visible: view.session !== null
                        anchors.baseline: sessionTitle.baseline
                        text: {
                            if (!view.session)
                                return ""
                            const time = view.sessionIndex === 0 ? view.session.day + ", " + view.session.time : view.session.time
                            return [view.session.game, time, view.clipCount(view.session.clips.length), view.session.size]
                                .filter(part => part.length > 0).join(" · ")
                        }
                    }
                }

                Note {
                    visible: !view.session
                    y: sessionHead.height + 8
                    font.pixelSize: 16
                    text: appCore.saveReplayShortcut.length > 0
                        ? qsTr("Oyundayken %1 tuşlarına bas, son %2 saniye buraya gelir.")
                            .arg(appCore.saveReplayShortcut).arg(configManager.currentReplaySec)
                        : qsTr("Klip kaydetmek için ayarlardan bir kısayol seç.")
                }

                Picture {
                    id: hero
                    objectName: "homeHero"
                    visible: view.latest !== null
                    y: sessionHead.height + 10
                    width: middle.heroWidth
                    height: middle.heroHeight
                    item: view.latest
                    badgeSize: 21
                    sharper: view.latest && clipMedia.posterId === view.latest.mediaId ? clipMedia.posterUrl : ""

                    readonly property real posterFor: view.latest ? view.latest.mediaId : 0
                    onPosterForChanged: clipMedia.loadPoster(hero.posterFor)
                    Component.onCompleted: clipMedia.loadPoster(hero.posterFor)

                    onClicked: view.openRequested(view.latest.mediaId)

                    Rectangle {
                        anchors.centerIn: parent
                        width: 60
                        height: 60
                        radius: Theme.pillRadius
                        color: hero.hovered ? Theme.primary : Qt.rgba(0.027, 0.027, 0.031, 0.8)

                        GlyphIcon {
                            anchors.centerIn: parent
                            scale: 1.6
                            name: "play"
                            tint: hero.hovered ? Theme.textOnPrimary : Theme.ink
                        }
                    }
                }

                Item {
                    visible: view.latest !== null
                    y: hero.y + hero.height + 10
                    width: hero.width
                    height: 42

                    Text {
                        textFormat: Text.PlainText
                        anchors.verticalCenter: parent.verticalCenter
                        width: heroActions.x - 12
                        text: view.latest ? view.latest.title : ""
                        font: appCore.titleFont(24)
                        color: Theme.ink
                        elide: Text.ElideRight
                    }

                    Row {
                        id: heroActions
                        anchors.right: parent.right
                        spacing: 8

                        StageButton {
                            objectName: "homeDeleteButton"
                            glyph: "trash"
                            tip: qsTr("Sil")
                            onClicked: view.remove(view.latest.mediaId)
                        }
                        StageButton {
                            visible: hero.width >= 440
                            glyph: view.latest && view.latest.favorite ? "starFilled" : "star"
                            tip: view.latest && view.latest.favorite ? qsTr("Favorilerden çıkar") : qsTr("Favorilere ekle")
                            onClicked: libraryModel.toggleFavorite(view.latest.mediaId)
                        }
                        StageButton {
                            objectName: "homeSaveButton"
                            glyph: view.latest && view.savedId === view.latest.mediaId ? "check" : "save"
                            tip: qsTr("Masaüstüne kaydet")
                            onClicked: clipMedia.saveCopy(view.latest.mediaId)
                        }
                        StageButton {
                            objectName: "homeTrimButton"
                            glyph: "crop"
                            text: hero.width >= 540 ? qsTr("Kırp") : ""
                            tip: hero.width >= 540 ? "" : qsTr("Kırp")
                            onClicked: view.trimRequested(view.latest.mediaId)
                        }
                        StageButton {
                            objectName: "homeCopyButton"
                            primary: true
                            glyph: view.latest && view.copiedId === view.latest.mediaId ? "check" : "copy"
                            text: view.latest && view.copiedId === view.latest.mediaId ? qsTr("Kopyalandı") : qsTr("Klibi kopyala")
                            onClicked: clipMedia.copyMedia(view.latest.mediaId)
                        }
                    }
                }

                Column {
                    id: otherClips
                    x: hero.width + 26
                    y: hero.y
                    width: middle.mainWidth - x
                    spacing: 12

                    Repeater {
                        model: view.clips.slice(1)

                        Item {
                            id: clipRow

                            required property var modelData
                            readonly property bool copied: view.copiedId === clipRow.modelData.mediaId

                            width: otherClips.width
                            height: Math.floor((middle.heroHeight + 12) / middle.rows) - 12

                            Picture {
                                id: rowPicture
                                width: Math.min(Math.round(parent.height * 16 / 9), Math.round(parent.width * 0.56),
                                    parent.width - rowActions.implicitWidth - 14)
                                height: Math.round(width * 9 / 16)
                                anchors.verticalCenter: parent.verticalCenter
                                item: clipRow.modelData
                                onClicked: view.openRequested(clipRow.modelData.mediaId)
                            }

                            Column {
                                anchors.verticalCenter: parent.verticalCenter
                                x: rowPicture.width + 14
                                width: parent.width - x
                                spacing: 2

                                Text {
                                    textFormat: Text.PlainText
                                    width: parent.width
                                    text: clipRow.modelData.title
                                    font.family: Theme.fontSans
                                    font.pixelSize: 16
                                    font.weight: Font.DemiBold
                                    color: Theme.ink
                                    elide: Text.ElideRight
                                }
                                Note {
                                    width: parent.width
                                    text: clipRow.modelData.size
                                    font.pixelSize: 13
                                }
                                Row {
                                    id: rowActions
                                    topPadding: 6
                                    spacing: 6

                                    StageButton {
                                        implicitHeight: 32
                                        glyph: clipRow.copied ? "check" : "copy"
                                        tip: qsTr("Klibi kopyala")
                                        onClicked: clipMedia.copyMedia(clipRow.modelData.mediaId)
                                    }
                                    StageButton {
                                        implicitHeight: 32
                                        glyph: view.savedId === clipRow.modelData.mediaId ? "check" : "save"
                                        tip: qsTr("Masaüstüne kaydet")
                                        onClicked: clipMedia.saveCopy(clipRow.modelData.mediaId)
                                    }
                                    StageButton {
                                        implicitHeight: 32
                                        glyph: "crop"
                                        tip: qsTr("Kırp")
                                        onClicked: view.trimRequested(clipRow.modelData.mediaId)
                                    }
                                    StageButton {
                                        implicitHeight: 32
                                        glyph: clipRow.modelData.favorite ? "starFilled" : "star"
                                        tip: clipRow.modelData.favorite ? qsTr("Favorilerden çıkar") : qsTr("Favorilere ekle")
                                        onClicked: libraryModel.toggleFavorite(clipRow.modelData.mediaId)
                                    }
                                    StageButton {
                                        objectName: "homeRowDeleteButton"
                                        implicitHeight: 32
                                        glyph: "trash"
                                        tip: qsTr("Sil")
                                        onClicked: view.remove(clipRow.modelData.mediaId)
                                    }
                                }
                            }
                        }
                    }

                    StageButton {
                        visible: view.session !== null && view.session.clips.length > 1 + middle.rows
                        implicitHeight: 32
                        readonly property int rest: view.session ? view.session.clips.length - 1 - middle.rows : 0
                        text: rest === 1 ? qsTr("1 klip daha") : qsTr("%1 klip daha").arg(rest)
                        onClicked: view.pageRequested(0)
                    }
                }

                Column {
                    parent: view.wide ? middle : narrowSide
                    x: view.wide ? middle.width - middle.sideWidth : 0
                    y: view.wide ? hero.y : 0
                    width: view.wide ? middle.sideWidth : narrowSide.width
                    spacing: 24

                    Column {
                        visible: view.sessions.length > 1
                        width: parent.width
                        spacing: 2

                        Note { text: qsTr("Oturumlar") }

                        Repeater {
                            model: view.sessions

                            Item {
                                id: sessionEntry

                                required property var modelData
                                required property int index
                                readonly property bool active: sessionEntry.index === view.sessionIndex
                                readonly property bool visualFocus: sessionEntry.activeFocus

                                objectName: "homeSession_" + sessionEntry.index
                                width: view.wide ? middle.sideWidth : narrowSide.width
                                height: 46
                                activeFocusOnTab: true
                                Keys.onReturnPressed: view.sessionIndex = sessionEntry.index
                                Keys.onSpacePressed: view.sessionIndex = sessionEntry.index

                                Column {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width

                                    Text {
                                        textFormat: Text.PlainText
                                        width: parent.width
                                        text: [sessionEntry.modelData.day, sessionEntry.modelData.game]
                                            .filter(part => part.length > 0).join(" · ")
                                        font.family: Theme.fontSans
                                        font.pixelSize: 15
                                        font.weight: Font.DemiBold
                                        color: sessionEntry.active || sessionMouse.containsMouse ? Theme.ink : Theme.mute
                                        elide: Text.ElideRight
                                    }
                                    Note {
                                        width: parent.width
                                        text: sessionEntry.modelData.time + " · " + view.clipCount(sessionEntry.modelData.clips.length)
                                        font.pixelSize: 13
                                        color: sessionEntry.active ? Theme.primary : Theme.faint
                                    }
                                }

                                MouseArea {
                                    id: sessionMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: view.sessionIndex = sessionEntry.index
                                }
                            }
                        }
                    }

                    Column {
                        width: parent.width
                        spacing: 2

                        Note { text: qsTr("Depolama") }
                        Text {
                            textFormat: Text.PlainText
                            text: qsTr("%1 boş").arg(appCore.captureDriveFreeText)
                            font: appCore.titleFont(26)
                            color: Theme.ink
                        }
                        Note {
                            width: parent.width
                            text: qsTr("Klipler ve görüntüler %1").arg(libraryModel.formattedTotalSize)
                            font.pixelSize: 13
                        }
                    }
                }
            }

            Column {
                id: shots

                readonly property var ids: {
                    const revision = libraryModel.layoutRevision
                    return libraryModel.latestScreenshots(16)
                }

                visible: shots.ids.length > 0
                width: parent.width
                spacing: 10

                Item {
                    width: parent.width
                    height: shotsTitle.height

                    Heading {
                        id: shotsTitle
                        text: qsTr("Son görüntüler")
                    }
                    StageButton {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        implicitHeight: 30
                        text: qsTr("Tümünü gör")
                        onClicked: view.pageRequested(1)
                    }
                }

                Item {
                    width: parent.width
                    height: 112

                    Repeater {
                        // As many whole pictures as fit on one line.
                        model: {
                            const revision = libraryModel.revision
                            const result = []
                            let x = 0
                            for (const id of shots.ids) {
                                const item = libraryModel.itemAt(libraryModel.rowOf(id))
                                const ratio = item.width > 0 && item.height > 0 ? item.width / item.height : 16 / 9
                                const width = Math.round(Math.max(96, Math.min(230, 112 * ratio)))
                                if (x + width > shots.width)
                                    break
                                result.push({ item: item, x: x, width: width })
                                x += width + 10
                            }
                            return result
                        }

                        Picture {
                            id: shot
                            required property var modelData
                            required property int index
                            objectName: "homeShot_" + shot.index
                            x: shot.modelData.x
                            width: shot.modelData.width
                            height: 112
                            item: shot.modelData.item
                            onClicked: view.openRequested(shot.modelData.item.mediaId)

                            DarkToolTip {
                                targetHovered: shot.hovered
                                preferAbove: true
                                text: [shot.modelData.item.title, shot.modelData.item.details]
                                    .filter(part => part.length > 0).join(" · ")
                            }
                        }
                    }
                }
            }

            Item {
                id: narrowSide
                visible: !view.wide
                width: parent.width
                height: childrenRect.height
            }
        }
    }

    ConfirmPanel {
        id: confirmPanel
    }
}
