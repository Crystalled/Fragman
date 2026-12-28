pragma ComponentBehavior: Bound

import QtQuick
import Fragman.UI

Item {
    id: card

    property var item: ({})
    property int imageHeight: 100
    property bool whole: false
    property bool current: false
    property bool selecting: false
    readonly property real mediaId: card.item.mediaId || 0
    readonly property bool favorite: card.item.favorite === true
    readonly property bool selected: card.item.selected === true
    readonly property bool trashed: card.item.trashed === true
    readonly property bool hovered: hover.hovered

    signal opened()
    signal menuRequested()
    signal selectionToggled()
    signal favoriteToggled()
    signal copyRequested()
    signal deleteRequested()
    signal dragStarted()
    signal restoreRequested()

    HoverHandler {
        id: hover
    }

    Rectangle {
        id: frame
        width: parent.width
        height: card.imageHeight
        radius: Theme.pillRadius
        color: Theme.surfaceCard

        Image {
            anchors.centerIn: parent
            width: card.whole && card.item.width > 0 ? Math.min(parent.width, card.item.width) : parent.width
            height: parent.height
            source: card.item.thumbnailUrl || ""
            sourceSize.width: card.whole ? 0 : Math.min(640, Math.ceil(frame.width * Screen.devicePixelRatio / 80) * 80)
            fillMode: card.whole ? Image.PreserveAspectFit : Image.PreserveAspectCrop
            asynchronous: true
        }

        Rectangle {
            visible: durationText.text.length > 0
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 6
            width: durationText.implicitWidth + 10
            height: 22
            radius: 3
            color: Qt.rgba(0.027, 0.027, 0.031, 0.8)

            Text {
                id: durationText
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: card.item.duration || ""
                font: appCore.titleFont(16)
                color: Theme.ink
            }
        }

        Rectangle {
            visible: card.favorite
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.margins: 6
            width: 22
            height: 22
            radius: 3
            color: Qt.rgba(0.027, 0.027, 0.031, 0.8)

            GlyphIcon {
                anchors.centerIn: parent
                name: "starFilled"
                tint: Theme.primary
            }
        }

        Rectangle {
            visible: card.selected || card.current || card.hovered
            anchors.fill: parent
            anchors.margins: -2
            radius: Theme.pillRadius + 2
            color: "transparent"
            border.width: 2
            border.color: card.selected || card.current ? Theme.primary : Theme.ink
        }

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            cursorShape: Qt.PointingHandCursor
            onClicked: function(mouse) {
                if (mouse.button === Qt.RightButton)
                    card.menuRequested()
                else if (card.selecting || (mouse.modifiers & Qt.ControlModifier))
                    card.selectionToggled()
                else
                    card.opened()
            }
        }

        FileDrag {
            enabled: !card.trashed
            onStarted: card.dragStarted()
        }

        Rectangle {
            visible: card.selected || card.selecting || card.hovered
            x: 6
            y: 6
            width: 24
            height: 24
            radius: 3
            color: card.selected ? Theme.primary : Qt.rgba(0.027, 0.027, 0.031, 0.8)
            border.width: card.selected ? 0 : 1.5
            border.color: checkMouse.containsMouse ? Theme.ink : Theme.mute

            GlyphIcon {
                anchors.centerIn: parent
                visible: card.selected || checkMouse.containsMouse
                name: "check"
                tint: card.selected ? Theme.textOnPrimary : Theme.ink
            }

            MouseArea {
                id: checkMouse
                anchors.fill: parent
                anchors.margins: -4
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: card.selectionToggled()
            }
        }

        Loader {
            active: card.hovered && !card.selecting
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 6

            sourceComponent: Row {
                spacing: 4

                StageButton {
                    visible: !card.trashed && !deleteButton.confirming && frame.width >= 136
                    implicitHeight: 28
                    solid: true
                    glyph: "copy"
                    tip: qsTr("Kopyala")
                    onClicked: card.copyRequested()
                }
                StageButton {
                    visible: !card.trashed && !deleteButton.confirming && frame.width >= 104
                    implicitHeight: 28
                    solid: true
                    glyph: card.favorite ? "starFilled" : "star"
                    tip: card.favorite ? qsTr("Favorilerden çıkar") : qsTr("Favorilere ekle")
                    onClicked: card.favoriteToggled()
                }
                StageButton {
                    objectName: "restoreButton"
                    visible: card.trashed && !deleteButton.confirming
                    implicitHeight: 28
                    solid: true
                    glyph: "restore"
                    tip: qsTr("Geri yükle")
                    onClicked: card.restoreRequested()
                }
                DeleteButton {
                    id: deleteButton
                    permanent: card.trashed
                    implicitHeight: 28
                    solid: true
                    onConfirmed: card.deleteRequested()
                }
            }
        }
    }

    Column {
        anchors.top: frame.bottom
        anchors.topMargin: 6
        width: parent.width

        Text {
            textFormat: Text.PlainText
            width: parent.width
            text: card.item.title || ""
            font.family: Theme.fontSans
            font.pixelSize: 14
            font.weight: Font.DemiBold
            color: Theme.ink
            elide: Text.ElideRight
        }
        Text {
            textFormat: Text.PlainText
            width: parent.width
            text: card.item.details || ""
            font.family: Theme.fontSans
            font.pixelSize: 13
            color: Theme.faint
            elide: Text.ElideRight
        }
    }
}
