pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ClipStudio.UI

Flickable {
    id: view

    property int cardRadius: 8
    property int controlRadius: 8
    property int contentPadding: 24

    signal openLibraryRequested()
    signal openSettingsRequested()
    signal openMediaRequested(real mediaId)

    readonly property var recentItems: libraryModel.recentItems

    clip: true
    boundsBehavior: Flickable.StopAtBounds
    flickableDirection: Flickable.VerticalFlick
    pixelAligned: true
    maximumFlickVelocity: 4500
    flickDeceleration: 3200
    contentWidth: width
    contentHeight: contentColumn.y + contentColumn.implicitHeight + view.contentPadding
    ScrollBar.vertical: DarkScrollBar {}

    SmoothWheelHandler {
        flickable: view
        pixelsPerNotch: 150
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: 220
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.rgba(0.118, 0.843, 0.376, 0.14) }
            GradientStop { position: 1.0; color: "transparent" }
        }
    }

    component MetricCard: Rectangle {
        id: mCard

        property string titleText: ""
        property string valueText: ""
        property string detailText: ""
        property color accentColor: Theme.ink
        property bool interactive: false
        signal clicked()

        Layout.fillWidth: true
        implicitHeight: 96
        radius: view.cardRadius
        color: mMouse.containsMouse ? Theme.surfaceRaised : Theme.surfaceCard
        border.width: mMouse.containsMouse ? Theme.borderWidth : 0
        border.color: Theme.hairlineStrong

        Behavior on color {
            ColorAnimation { duration: Theme.animFast }
        }

        MouseArea {
            id: mMouse
            anchors.fill: parent
            enabled: mCard.interactive
            hoverEnabled: mCard.interactive
            cursorShape: Qt.PointingHandCursor
            onClicked: mCard.clicked()
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            spacing: 5

            Text {
                text: mCard.titleText
                font.family: Theme.fontSans
                font.pixelSize: 12
                font.weight: Font.Medium
                color: Theme.mute
                elide: Text.ElideRight
                Layout.fillWidth: true
            }

            Text {
                text: mCard.valueText
                font: appCore.monoFont(18, false, 0.0, true)
                color: mCard.accentColor
                elide: Text.ElideRight
                Layout.fillWidth: true
            }

            Text {
                text: mCard.detailText
                font.family: Theme.fontSans
                font.pixelSize: 12
                color: Theme.faint
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
        }
    }

    component PillActionBtn: Button {
        id: paBtn

        property bool activeAccent: false

        implicitHeight: 34
        leftPadding: 16
        rightPadding: 16

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }

        contentItem: Text {
            text: paBtn.text
            font.family: Theme.fontSans
            font.pixelSize: 12
            font.weight: Font.Bold
            color: !paBtn.enabled
                ? Theme.faint
                : (paBtn.activeAccent ? Theme.textOnPrimary : Theme.ink)
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            radius: Theme.pillRadius
            color: paBtn.activeAccent
                ? (paBtn.down ? Theme.primaryPressed : (paBtn.hovered ? Theme.primaryHover : Theme.primary))
                : (paBtn.down ? Theme.surfacePressed : (paBtn.hovered ? Theme.surfaceRaised : Theme.surfaceElevated))

            Behavior on color {
                ColorAnimation { duration: Theme.animFast }
            }
        }
    }

    ColumnLayout {
        id: contentColumn
        width: Math.max(320, Math.min(parent.width - (view.contentPadding * 2), 1180))
        x: Math.max(view.contentPadding, Math.round((parent.width - width) / 2))
        y: 20
        spacing: 22

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 14

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4

                Text {
                    text: qsTr("Ana Sayfa")
                    font: appCore.displayFont(28, -0.3)
                    color: Theme.ink
                }

                Text {
                    text: qsTr("Anlık tekrar, kayıt ve ekran görüntüsü kontrollerine buradan hızlıca erişin.")
                    font.family: Theme.fontSans
                    font.pixelSize: 13
                    color: Theme.mute
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
            }

            Flow {
                Layout.fillWidth: true
                spacing: 8

                PillActionBtn {
                    visible: appCore.backendAvailable
                    activeAccent: appCore.replayArmed
                    text: appCore.replayArmed ? qsTr("Anlık Tekrarı Kapat") : qsTr("Anlık Tekrarı Aç")
                    onClicked: appCore.toggleReplayArm()
                }

                PillActionBtn {
                    visible: appCore.backendAvailable && appCore.replayArmed
                    text: qsTr("Son Klibi Kaydet")
                    onClicked: appCore.saveReplayClip()
                }

                PillActionBtn {
                    text: qsTr("Tam Ekran Görüntüsü")
                    onClicked: appCore.captureFullscreenScreenshot()
                }

                PillActionBtn {
                    text: qsTr("Bölge Yakala")
                    onClicked: appCore.captureRegionScreenshot()
                }

                PillActionBtn {
                    text: qsTr("Kayıt Klasörünü Aç")
                    onClicked: appCore.openOutputDirectory()
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 10

            Text {
                text: qsTr("Sistem Özeti")
                font.family: Theme.fontSans
                font.pixelSize: 17
                font.weight: Font.Bold
                color: Theme.ink
            }

            GridLayout {
                Layout.fillWidth: true
                columns: contentColumn.width >= 680 ? 4 : 2
                columnSpacing: 12
                rowSpacing: 12

                MetricCard {
                    titleText: qsTr("RAM Kullanımı")
                    valueText: appCore.formattedProcessRam
                    detailText: appCore.windowOpen ? qsTr("Arayüz etkin") : qsTr("Arka plan")
                    accentColor: Theme.ink
                }

                MetricCard {
                    titleText: qsTr("Yakalama Profili")
                    valueText: appCore.vramStatusLabel
                    detailText: configManager.lowVramOptimization
                        ? qsTr("Performans modu açık")
                        : qsTr("Standart profil")
                    accentColor: (!appCore.replayArmed && !appCore.recordingActive)
                        ? Theme.primary
                        : Theme.statusInfo
                }

                MetricCard {
                    interactive: true
                    titleText: qsTr("Kütüphane ve Disk")
                    valueText: qsTr("%1 öğe").arg(libraryModel.totalCount)
                    detailText: (configManager.quotaEnabled && configManager.quotaMaxGb > 0)
                        ? (libraryModel.formattedTotalSize + "  ·  " + qsTr("Kota: %1 GB").arg(configManager.quotaMaxGb))
                        : (libraryModel.formattedTotalSize + "  ·  " + qsTr("Boş: %1").arg(appCore.captureDriveFreeText))
                    onClicked: view.openLibraryRequested()
                }

                MetricCard {
                    titleText: qsTr("Kodlayıcı ve Tampon")
                    valueText: appCore.activeEncoderSummary
                    detailText: appCore.replayBufferSummary
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 10

            RowLayout {
                Layout.fillWidth: true

                Text {
                    text: qsTr("Son Kayıtlar")
                    font.family: Theme.fontSans
                    font.pixelSize: 17
                    font.weight: Font.Bold
                    color: Theme.ink
                }

                Item {
                    Layout.fillWidth: true
                }

                Button {
                    id: viewAllBtn
                    implicitHeight: 28
                    leftPadding: 10
                    rightPadding: 10
                    onClicked: view.openLibraryRequested()

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }

                    contentItem: Text {
                        text: qsTr("Tümünü Gör")
                        font.family: Theme.fontSans
                        font.pixelSize: 12
                        font.weight: Font.Bold
                        color: viewAllBtn.hovered ? Theme.ink : Theme.mute
                        verticalAlignment: Text.AlignVCenter
                    }

                    background: Item {}
                }
            }

            Rectangle {
                visible: view.recentItems.length === 0
                Layout.fillWidth: true
                implicitHeight: emptyHomeCol.implicitHeight + 36
                radius: view.cardRadius
                color: Theme.surfaceCard

                ColumnLayout {
                    id: emptyHomeCol
                    anchors.centerIn: parent
                    width: parent.width - 36
                    spacing: 8

                    Text {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: qsTr("Henüz kayıt veya ekran görüntüsü yok")
                        font.family: Theme.fontSans
                        font.pixelSize: 14
                        font.weight: Font.Bold
                        color: Theme.ink
                    }

                    Text {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: qsTr("Üstteki araçlarla kayıt veya ekran görüntüsü alabilir ya da klasörü tarayabilirsiniz.")
                        font.family: Theme.fontSans
                        font.pixelSize: 12
                        color: Theme.mute
                    }

                    PillActionBtn {
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Kayıt Klasörünü Tara")
                        onClicked: appCore.rescanLibrary()
                    }
                }
            }

            Flow {
                id: recentFlow
                visible: view.recentItems.length > 0
                Layout.fillWidth: true
                spacing: 12

                readonly property int cols: contentColumn.width >= 760 ? 4 : (contentColumn.width >= 500 ? 2 : 1)
                readonly property real cardWidth: Math.floor((contentColumn.width - ((cols - 1) * 12)) / cols)

                Repeater {
                    model: view.recentItems

                    delegate: MediaCard {
                        id: recentCard

                        required property var modelData

                        width: recentFlow.cardWidth
                        height: Math.round(recentFlow.cardWidth * 9 / 16) + 80
                        mediaId: recentCard.modelData.mediaId
                        filePath: recentCard.modelData.filePath
                        fileName: recentCard.modelData.fileName
                        mediaType: recentCard.modelData.mediaType
                        gameName: recentCard.modelData.gameName
                        thumbnailUrl: recentCard.modelData.thumbnailUrl
                        formattedDate: recentCard.modelData.formattedDate
                        formattedDuration: recentCard.modelData.formattedDuration
                        formattedSize: recentCard.modelData.formattedSize
                        resolutionText: recentCard.modelData.resolutionText
                        favorite: recentCard.modelData.favorite
                        selected: false
                        selectable: false
                        cardRadius: view.cardRadius
                        controlRadius: view.controlRadius

                        onOpenRequested: view.openMediaRequested(recentCard.modelData.mediaId)
                        onToggleFavoriteRequested: libraryModel.toggleFavorite(recentCard.modelData.mediaId)
                        onToggleSelectionRequested: {}
                        onCopyRequested: libraryModel.copyFileToClipboard(recentCard.modelData.filePath, recentCard.modelData.mediaType)
                        onRevealRequested: libraryModel.revealInFolder(recentCard.modelData.filePath)
                        onDeleteRequested: libraryModel.deleteItem(recentCard.modelData.mediaId, true)
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: hkCol.implicitHeight + 32
            radius: view.cardRadius
            color: Theme.surfaceCard

            ColumnLayout {
                id: hkCol
                anchors.fill: parent
                anchors.margins: 16
                spacing: 12

                RowLayout {
                    Layout.fillWidth: true

                    Text {
                        text: qsTr("Etkin Kısayollar")
                        font.family: Theme.fontSans
                        font.pixelSize: 16
                        font.weight: Font.Bold
                        color: Theme.ink
                    }

                    Item {
                        Layout.fillWidth: true
                    }

                    PillActionBtn {
                        text: qsTr("Kısayolları Düzenle")
                        onClicked: view.openSettingsRequested()
                    }
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: contentColumn.width >= 680 ? 3 : 2
                    columnSpacing: 10
                    rowSpacing: 10

                    Repeater {
                        model: appCore.hotkeyBindingsSummary

                        delegate: Rectangle {
                            id: hkTile

                            required property var modelData

                            Layout.fillWidth: true
                            implicitHeight: 38
                            radius: Theme.pillRadius
                            color: hkMouse.containsMouse ? Theme.surfaceRaised : Theme.surfaceElevated

                            Behavior on color {
                                ColorAnimation { duration: Theme.animFast }
                            }

                            MouseArea {
                                id: hkMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: view.openSettingsRequested()
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 14
                                anchors.rightMargin: 12
                                spacing: 8

                                Text {
                                    Layout.fillWidth: true
                                    text: hkTile.modelData.label
                                    font.family: Theme.fontSans
                                    font.pixelSize: 12
                                    color: Theme.body
                                    elide: Text.ElideRight
                                }

                                Rectangle {
                                    implicitHeight: 24
                                    implicitWidth: seqText.implicitWidth + 14
                                    radius: 5
                                    color: Theme.surfaceRaised

                                    Text {
                                        id: seqText
                                        anchors.centerIn: parent
                                        text: hkTile.modelData.displaySequence || hkTile.modelData.sequence
                                        font: appCore.monoFont(11, false, 0.0, true)
                                        color: Theme.ink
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
