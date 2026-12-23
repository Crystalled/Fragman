pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import ClipStudio.UI

Rectangle {
    id: card

    property real mediaId: 0
    property string filePath: ""
    property string fileName: ""
    property string mediaType: "clip"
    property string gameName: ""
    property string thumbnailUrl: ""
    property string formattedDate: ""
    property string formattedDuration: ""
    property string formattedSize: ""
    property string resolutionText: ""
    property bool favorite: false
    property bool selected: false
    property bool selectable: true
    property bool confirmDelete: false
    property int cardRadius: 8
    property int controlRadius: 8

    signal openRequested()
    signal toggleFavoriteRequested()
    signal toggleSelectionRequested()
    signal copyRequested()
    signal revealRequested()
    signal deleteRequested()

    readonly property bool hovered: cardHover.hovered

    onHoveredChanged: {
        if (!hovered) {
            confirmDelete = false
            deleteConfirmTimer.stop()
        }
    }

    HoverHandler {
        id: cardHover
    }

    Timer {
        id: deleteConfirmTimer
        interval: 3000
        repeat: false
        onTriggered: card.confirmDelete = false
    }

    function mediaTypeLabel() {
        if (card.mediaType === "screenshot")
            return qsTr("Ekran Görüntüsü")
        if (card.mediaType === "recording")
            return qsTr("Kayıt")
        return qsTr("Klip")
    }

    radius: card.cardRadius
    color: card.hovered ? Theme.surfaceRaised : Theme.surfaceCard
    border.width: card.selected ? 2 : 0
    border.color: card.selected ? Theme.primary : "transparent"

    Behavior on color {
        ColorAnimation { duration: Theme.animFast }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 10

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: 6
            color: Theme.surface

            Image {
                id: thumbImage
                anchors.fill: parent
                source: card.thumbnailUrl
                sourceSize.width: 320
                sourceSize.height: 180
                asynchronous: true
                cache: false
                fillMode: Image.PreserveAspectCrop
                visible: status === Image.Ready
            }

            Text {
                anchors.centerIn: parent
                visible: thumbImage.status !== Image.Ready
                text: card.gameName.length > 0 ? card.gameName : card.fileName
                font.family: Theme.fontSans
                font.pixelSize: 13
                font.weight: Font.Bold
                color: Theme.faint
                elide: Text.ElideMiddle
                width: parent.width - 28
                horizontalAlignment: Text.AlignHCenter
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 44
                gradient: Gradient {
                    GradientStop { position: 0.0; color: "transparent" }
                    GradientStop { position: 1.0; color: Qt.rgba(0, 0, 0, 0.76) }
                }
            }

            MouseArea {
                id: cardMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: card.openRequested()
            }

            Rectangle {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.margins: 8
                width: 24
                height: 24
                radius: 12
                visible: card.selectable && (card.hovered || card.selected)
                color: card.selected ? Theme.primary : Qt.rgba(0, 0, 0, 0.72)

                Text {
                    anchors.centerIn: parent
                    text: card.selected ? "✓" : ""
                    font.family: Theme.fontSans
                    font.pixelSize: 12
                    font.weight: Font.Bold
                    color: Theme.textOnPrimary
                }

                MouseArea {
                    id: selectMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: card.toggleSelectionRequested()
                }
            }

            Rectangle {
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 8
                width: 26
                height: 26
                radius: 13
                visible: card.hovered || card.favorite
                color: Qt.rgba(0, 0, 0, 0.72)

                Text {
                    anchors.centerIn: parent
                    text: card.favorite ? "★" : "☆"
                    font.pixelSize: 13
                    color: card.favorite ? Theme.primary : Theme.mute
                }

                MouseArea {
                    id: favMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: card.toggleFavoriteRequested()
                }
            }

            Rectangle {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: 8
                implicitHeight: 20
                implicitWidth: typeText.implicitWidth + 14
                radius: 4
                color: Qt.rgba(0, 0, 0, 0.78)

                Text {
                    id: typeText
                    anchors.centerIn: parent
                    text: card.mediaTypeLabel()
                    font.family: Theme.fontSans
                    font.pixelSize: 11
                    font.weight: Font.Bold
                    color: Theme.ink
                }
            }

            Rectangle {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 8
                visible: badgeMetric.text.length > 0 && !(card.hovered && card.mediaType !== "screenshot")
                implicitHeight: 20
                implicitWidth: badgeMetric.implicitWidth + 14
                radius: 4
                color: Qt.rgba(0, 0, 0, 0.78)

                Text {
                    id: badgeMetric
                    anchors.centerIn: parent
                    text: card.formattedDuration.length > 0 ? card.formattedDuration : card.resolutionText
                    font: appCore.monoFont(10)
                    color: Theme.ink
                }
            }

            Rectangle {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 8
                width: 34
                height: 34
                radius: 17
                opacity: (card.hovered && card.mediaType !== "screenshot") ? 1.0 : 0.0
                scale: card.hovered ? 1.0 : 0.88
                visible: opacity > 0.01
                color: Theme.primary

                Behavior on opacity {
                    NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic }
                }
                Behavior on scale {
                    NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic }
                }

                Text {
                    anchors.centerIn: parent
                    anchors.horizontalCenterOffset: 1
                    text: "▶"
                    font.pixelSize: 13
                    color: Theme.textOnPrimary
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 46

            ColumnLayout {
                anchors.fill: parent
                spacing: 4

                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: titleTxt.implicitHeight

                    Text {
                        id: titleTxt
                        anchors.fill: parent
                        text: card.gameName.length > 0 ? card.gameName : card.fileName
                        font.family: Theme.fontSans
                        font.pixelSize: 14
                        font.weight: Font.Bold
                        color: Theme.ink
                        elide: Text.ElideRight
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: card.openRequested()
                    }
                }

                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 22

                    Text {
                        anchors.fill: parent
                        verticalAlignment: Text.AlignVCenter
                        visible: !card.hovered
                        text: card.formattedDate + (card.formattedSize.length > 0 ? "  ·  " + card.formattedSize : "")
                        font.family: Theme.fontSans
                        font.pixelSize: 12
                        color: Theme.mute
                        elide: Text.ElideRight
                    }

                    RowLayout {
                        anchors.fill: parent
                        visible: card.hovered
                        spacing: 5

                        Rectangle {
                            implicitHeight: 22
                            implicitWidth: copyLbl.implicitWidth + 14
                            radius: Theme.pillRadius
                            color: copyMouse.containsMouse ? Theme.surfacePressed : Theme.surfaceElevated

                            Text {
                                id: copyLbl
                                anchors.centerIn: parent
                                text: qsTr("Kopyala")
                                font.family: Theme.fontSans
                                font.pixelSize: 11
                                font.weight: Font.Bold
                                color: Theme.ink
                            }
                            MouseArea {
                                id: copyMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: card.copyRequested()
                            }
                        }

                        Rectangle {
                            implicitHeight: 22
                            implicitWidth: revLbl.implicitWidth + 14
                            radius: Theme.pillRadius
                            color: revealMouse.containsMouse ? Theme.surfacePressed : Theme.surfaceElevated

                            Text {
                                id: revLbl
                                anchors.centerIn: parent
                                text: qsTr("Klasör")
                                font.family: Theme.fontSans
                                font.pixelSize: 11
                                font.weight: Font.Bold
                                color: Theme.ink
                            }
                            MouseArea {
                                id: revealMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: card.revealRequested()
                            }
                        }

                        Item {
                            Layout.fillWidth: true
                        }

                        Rectangle {
                            implicitHeight: 22
                            implicitWidth: delLbl.implicitWidth + 14
                            radius: Theme.pillRadius
                            color: card.confirmDelete
                                ? Theme.statusErrorBg
                                : (deleteMouse.containsMouse ? Theme.statusErrorBg : Theme.surfaceElevated)

                            Behavior on color {
                                ColorAnimation { duration: Theme.animFast }
                            }

                            Text {
                                id: delLbl
                                anchors.centerIn: parent
                                text: card.confirmDelete ? qsTr("Onayla") : qsTr("Sil")
                                font.family: Theme.fontSans
                                font.pixelSize: 11
                                font.weight: Font.Bold
                                color: (card.confirmDelete || deleteMouse.containsMouse) ? Theme.ink : Theme.statusDanger
                            }
                            MouseArea {
                                id: deleteMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    if (configManager.confirmBeforeDelete && !card.confirmDelete) {
                                        card.confirmDelete = true
                                        deleteConfirmTimer.restart()
                                        return
                                    }
                                    card.confirmDelete = false
                                    deleteConfirmTimer.stop()
                                    card.deleteRequested()
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
