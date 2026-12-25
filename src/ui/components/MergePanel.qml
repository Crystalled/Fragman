pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import Fragman.UI

// Puts the chosen clips in order before they become one.
Popup {
    id: panel

    property var clips: []
    readonly property real totalMs: panel.clips.reduce((sum, clip) => sum + clip.durationMs, 0)

    signal accepted(var ids)

    function show(clips) {
        panel.clips = clips
        panel.open()
    }

    function move(from, to) {
        const next = panel.clips.slice()
        next.splice(to, 0, next.splice(from, 1)[0])
        panel.clips = next
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(520, parent ? parent.width - 48 : 520)
    height: Math.min(152 + panel.clips.length * 64, parent ? parent.height - 80 : 600)
    padding: 20
    modal: true
    focus: true

    Overlay.modal: Rectangle {
        color: Qt.rgba(0, 0, 0, 0.6)
    }

    background: Rectangle {
        radius: 6
        color: Theme.surfaceCard
        border.width: 1
        border.color: Theme.hairlineStrong
    }

    contentItem: Item {
        Text {
            id: heading
            text: qsTr("Klipleri birleştir")
            font: appCore.titleFont(28)
            color: Theme.ink
        }

        ListView {
            id: list
            anchors.top: heading.bottom
            anchors.topMargin: 12
            anchors.bottom: footer.top
            anchors.bottomMargin: 12
            width: parent.width
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: panel.clips
            ScrollBar.vertical: DarkScrollBar {}

            delegate: Item {
                id: entry

                required property var modelData
                required property int index

                width: list.width
                height: 64

                Text {
                    id: number
                    anchors.verticalCenter: parent.verticalCenter
                    width: 26
                    text: entry.index + 1
                    font: appCore.titleFont(20)
                    color: Theme.mute
                }

                Image {
                    id: picture
                    anchors.left: number.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: 92
                    height: 52
                    source: entry.modelData.thumbnailUrl
                    sourceSize.width: 184
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                }

                Column {
                    anchors.left: picture.right
                    anchors.leftMargin: 12
                    anchors.right: buttons.left
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter

                    Text {
                        width: parent.width
                        text: entry.modelData.title
                        font.family: Theme.fontSans
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        elide: Text.ElideRight
                    }
                    Text {
                        text: entry.modelData.duration
                        font.family: Theme.fontSans
                        font.pixelSize: 13
                        color: Theme.mute
                    }
                }

                Row {
                    id: buttons
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4

                    StageButton {
                        implicitHeight: 32
                        glyph: "up"
                        tip: qsTr("Öne al")
                        enabled: entry.index > 0
                        opacity: enabled ? 1 : 0.35
                        onClicked: panel.move(entry.index, entry.index - 1)
                    }
                    StageButton {
                        implicitHeight: 32
                        glyph: "down"
                        tip: qsTr("Arkaya al")
                        enabled: entry.index < panel.clips.length - 1
                        opacity: enabled ? 1 : 0.35
                        onClicked: panel.move(entry.index, entry.index + 1)
                    }
                }
            }
        }

        Item {
            id: footer
            anchors.bottom: parent.bottom
            width: parent.width
            height: 40

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Toplam %1 sn").arg(Math.round(panel.totalMs / 1000))
                font.family: Theme.fontSans
                font.pixelSize: 15
                color: Theme.mute
            }

            Row {
                anchors.right: parent.right
                spacing: 8

                StageButton {
                    implicitHeight: 40
                    text: qsTr("Vazgeç")
                    onClicked: panel.close()
                }
                StageButton {
                    objectName: "mergeAccept"
                    implicitHeight: 40
                    primary: true
                    text: qsTr("Birleştir")
                    onClicked: {
                        panel.accepted(panel.clips.map(clip => clip.mediaId))
                        panel.close()
                    }
                }
            }
        }
    }
}
