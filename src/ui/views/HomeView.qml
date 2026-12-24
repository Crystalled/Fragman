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
    readonly property int sideMargin: 28
    readonly property real innerWidth: Math.max(100, view.width - view.sideMargin * 2)
    readonly property bool wide: view.width >= 1220
    readonly property bool roomy: view.width >= 1160
    readonly property bool armed: appCore.replayArmed

    readonly property var sessions: {
        const revision = libraryModel.revision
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

    function trackIndex(role) {
        return configManager.audioTracks.findIndex(track => track.role === role)
    }

    onViewerOpenChanged: if (!view.viewerOpen) view.forceActiveFocus()
    Component.onCompleted: view.forceActiveFocus()
    Component.onDestruction: appCore.stopAudioLevels()

    Connections {
        target: clipMedia
        function onCopied(mediaId) {
            view.copiedId = mediaId
            copiedTimer.restart()
        }
    }

    Timer {
        id: copiedTimer
        interval: 1800
        onTriggered: view.copiedId = 0
    }

    Timer {
        interval: 80
        repeat: true
        running: meters.visible && !view.viewerOpen && !appCore.gameActive
            && view.Window.visibility !== Window.Minimized && view.Window.visibility !== Window.Hidden
        onRunningChanged: {
            if (!running)
                appCore.stopAudioLevels()
        }
        onTriggered: {
            const levels = appCore.takeAudioLevels()
            for (const meter of [gameMeter, chatMeter, systemMeter, micMeter])
                meter.show(levels[meter.track] || 0)
        }
    }

    component Heading: Text {
        font: appCore.titleFont(28)
        color: Theme.ink
    }

    component Note: Text {
        font.family: Theme.fontSans
        font.pixelSize: 14
        color: Theme.faint
        elide: Text.ElideRight
    }

    component Meter: Item {
        id: meter

        property string label: ""
        property string offLabel: ""
        property string programs: ""
        property bool optional: false
        property bool touched: false
        property int track: -1
        property int lit: 0
        readonly property bool on: meter.track >= 0 && configManager.audioTracks[meter.track].enabled
        readonly property int bars: 18
        // Only Windows sorts programs into tracks, and only while no fixed source is chosen.
        readonly property bool sorted: Qt.platform.os === "windows" && meter.track >= 0
            && !configManager.audioTracks[meter.track].sourceId

        function show(level) {
            const target = meter.on ? level * meter.bars : 0
            meter.lit = Math.round(target > meter.lit ? target : meter.lit * 0.8 + target * 0.2)
        }

        visible: meter.track >= 0 && (!meter.optional || meter.on || meter.touched)
        width: 118
        height: 38

        Row {
            spacing: 7

            GlyphIcon {
                anchors.verticalCenter: parent.verticalCenter
                name: meter.on ? "volume" : "muted"
                tint: meter.on ? Theme.mute : Theme.statusDanger
            }
            Text {
                text: meter.on ? meter.label : meter.offLabel
                font.family: Theme.fontSans
                font.pixelSize: 14
                font.weight: Font.Medium
                color: !meter.on ? Theme.statusDanger : (meterMouse.containsMouse ? Theme.ink : Theme.mute)
            }
        }

        Row {
            anchors.bottom: parent.bottom
            spacing: 2

            Repeater {
                model: meter.bars

                Rectangle {
                    required property int index
                    width: (meter.width - (meter.bars - 1) * 2) / meter.bars
                    height: 10
                    radius: 1
                    color: index < meter.lit ? Theme.body : Theme.surfaceHover
                }
            }
        }

        DarkToolTip {
            targetHovered: meterMouse.containsMouse
            text: (meter.sorted && meter.programs.length > 0 ? meter.programs + "\n" : "")
                + (meter.on ? qsTr("Kaydetmeyi durdur") : qsTr("Yeniden kaydet"))
        }

        MouseArea {
            id: meterMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: {
                meter.touched = true
                appCore.setAudioTrackEnabled(meter.track, !meter.on)
            }
        }
    }

    component Picture: Item {
        id: picture

        property var item: null
        property int badgeSize: 16
        readonly property bool hovered: pictureMouse.containsMouse

        signal clicked()

        Rectangle {
            anchors.fill: parent
            radius: Theme.pillRadius
            color: Theme.surfaceCard
        }
        Image {
            anchors.fill: parent
            source: picture.item ? picture.item.thumbnailUrl || "" : ""
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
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
                id: header
                readonly property bool sideBySide: statusRow.implicitWidth + meters.width + buttons.width + 42 <= width

                width: parent.width
                height: header.sideBySide || !meters.visible ? 70 : 122

                Column {
                    anchors.verticalCenter: buttons.verticalCenter
                    width: Math.max(0, (header.sideBySide && meters.visible ? meters.x : buttons.x) - 20)
                    spacing: 6

                    Row {
                        id: statusRow
                        spacing: 12

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 12
                            height: 12
                            radius: 6
                            color: view.armed ? Theme.primary : Theme.surfacePressed
                        }
                        Text {
                            objectName: "homeStatus"
                            text: !appCore.backendAvailable
                                ? qsTr("Kayıt kullanılamıyor")
                                : (view.armed ? qsTr("Anlık tekrar açık") : qsTr("Anlık tekrar kapalı"))
                            font: appCore.titleFont(view.roomy ? 38 : 32)
                            color: Theme.ink
                        }
                    }
                    Text {
                        visible: view.armed
                        width: parent.width
                        text: qsTr("Son %1 saniye hazır. Oyundayken %2 ile kaydet.")
                            .arg(configManager.replayDurationSec).arg(appCore.saveReplayShortcut)
                        font.family: Theme.fontSans
                        font.pixelSize: 15
                        color: Theme.mute
                        elide: Text.ElideRight
                    }
                }

                Row {
                    id: meters
                    visible: view.armed || appCore.recordingActive
                    x: header.sideBySide ? buttons.x - width - 22 : 0
                    y: header.sideBySide ? 16 : 84
                    spacing: 16

                    Meter {
                        id: gameMeter
                        label: qsTr("Oyun sesi")
                        offLabel: qsTr("Oyun kapalı")
                        programs: qsTr("Yalnızca oyunlar. Oyun açık değilken hareket etmez.")
                        track: view.trackIndex("game")
                    }
                    Meter {
                        id: chatMeter
                        optional: true
                        label: qsTr("Sohbet")
                        offLabel: qsTr("Sohbet kapalı")
                        programs: qsTr("Discord ve diğer sohbet uygulamaları")
                        track: view.trackIndex("chat")
                    }
                    Meter {
                        id: systemMeter
                        optional: true
                        label: qsTr("Diğer sesler")
                        offLabel: qsTr("Diğerleri kapalı")
                        programs: qsTr("Tarayıcı, müzik ve diğer uygulamalar")
                        track: view.trackIndex("system")
                    }
                    Meter {
                        id: micMeter
                        objectName: "homeMicMeter"
                        label: qsTr("Mikrofon")
                        offLabel: qsTr("Mikrofon kapalı")
                        track: view.trackIndex("mic")
                    }
                }

                Row {
                    id: buttons
                    visible: appCore.backendAvailable
                    anchors.right: parent.right
                    y: 14
                    spacing: 8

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
                        text: qsTr("Son %1 sn’yi kaydet").arg(configManager.replayDurationSec)
                        onClicked: appCore.saveReplayClip()
                    }
                }
            }

            Item {
                id: middle

                readonly property real sideWidth: view.wide ? 220 : 0
                readonly property real mainWidth: middle.width - (view.wide ? middle.sideWidth + 28 : 0)
                readonly property bool alone: !view.session || view.session.clips.length < 2
                readonly property int rows: Math.max(1, Math.min(3, Math.floor((middle.heroHeight + 12) / 90)))
                readonly property real heroWidth: Math.round(Math.min(
                    middle.mainWidth * (middle.alone ? 1 : (view.roomy ? 0.58 : 0.54)),
                    Math.max(320, (view.height - 344) * 16 / 9)))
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
                            return [view.session.game, time, qsTr("%1 klip").arg(view.session.clips.length), view.session.size]
                                .filter(part => part.length > 0).join(" · ")
                        }
                    }
                }

                Note {
                    visible: !view.session
                    y: sessionHead.height + 8
                    font.pixelSize: 16
                    text: qsTr("Oyundayken %1 tuşlarına bas, son %2 saniye buraya gelir.")
                        .arg(appCore.saveReplayShortcut).arg(configManager.replayDurationSec)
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
                            visible: hero.width >= 400
                            glyph: view.latest && view.latest.favorite ? "starFilled" : "star"
                            tip: view.latest && view.latest.favorite ? qsTr("Favorilerden çıkar") : qsTr("Favorilere ekle")
                            onClicked: libraryModel.toggleFavorite(view.latest.mediaId)
                        }
                        StageButton {
                            objectName: "homeTrimButton"
                            glyph: "crop"
                            text: hero.width >= 480 ? qsTr("Kırp") : ""
                            tip: hero.width >= 480 ? "" : qsTr("Kırp")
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
                                width: Math.min(Math.round(parent.height * 16 / 9), Math.round(parent.width * 0.56))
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
                                }
                            }
                        }
                    }

                    StageButton {
                        visible: view.session !== null && view.session.clips.length > 1 + middle.rows
                        implicitHeight: 32
                        text: view.session ? qsTr("%1 klip daha").arg(view.session.clips.length - 1 - middle.rows) : ""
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
                                        text: sessionEntry.modelData.time + " · " + qsTr("%1 klip").arg(sessionEntry.modelData.clips.length)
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
                    const revision = libraryModel.revision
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
}
