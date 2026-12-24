pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ClipStudio.UI

ComboBox {
    id: combo

    property int popupRadius: 4
    property int maxPopupHeight: 240
    property bool boldDisplay: false

    implicitHeight: 38
    leftPadding: 14
    rightPadding: 30
    wheelEnabled: false

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    contentItem: Text {
        text: combo.displayText
        font.family: Theme.fontSans
        font.pixelSize: 14
        font.weight: combo.boldDisplay ? Font.DemiBold : Font.Medium
        color: combo.hovered ? Theme.ink : Theme.body
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: Item {
        x: combo.width - width - 11
        y: Math.round((combo.height - height) / 2)
        width: 12
        height: 12
        rotation: combo.popup.visible ? 180 : 0

        Behavior on rotation {
            NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic }
        }

        Rectangle {
            width: 6
            height: 1.5
            radius: 0.75
            x: 1
            y: 5
            rotation: 45
            antialiasing: true
            color: combo.hovered ? Theme.ink : Theme.mute
        }

        Rectangle {
            width: 6
            height: 1.5
            radius: 0.75
            x: 5
            y: 5
            rotation: -45
            antialiasing: true
            color: combo.hovered ? Theme.ink : Theme.mute
        }
    }

    background: Rectangle {
        radius: Theme.pillRadius
        color: combo.popup.visible
            ? Theme.surfaceRaised
            : (combo.hovered ? Theme.surfaceRaised : Theme.surfaceElevated)
        border.width: Theme.borderWidth
        border.color: (combo.popup.visible || combo.activeFocus) ? Theme.primary : "transparent"

        Behavior on color {
            ColorAnimation { duration: Theme.animFast }
        }
    }

    popup: Popup {
        y: combo.height + 4
        width: combo.width
        padding: 4
        margins: 6

        contentItem: ListView {
            id: popupList
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            pixelAligned: true
            implicitHeight: Math.min(combo.maxPopupHeight, contentHeight)
            model: combo.popup.visible ? combo.delegateModel : null
            ScrollBar.vertical: DarkScrollBar {}

            SmoothWheelHandler {
                flickable: popupList
                pixelsPerNotch: 110
            }
        }

        background: Rectangle {
            radius: combo.popupRadius
            color: Theme.surfaceHover
            border.width: Theme.borderWidth
            border.color: Theme.hairlineStrong
        }
    }

    delegate: ItemDelegate {
        id: delItem

        required property var modelData
        required property int index

        readonly property bool isSelected: delItem.index === combo.currentIndex
        readonly property string resolvedText: {
            if (typeof delItem.modelData === "string") {
                return delItem.modelData
            }
            if (delItem.modelData && combo.textRole && delItem.modelData[combo.textRole] !== undefined) {
                return String(delItem.modelData[combo.textRole])
            }
            return ""
        }

        width: combo.width - 8
        height: 32
        highlighted: combo.highlightedIndex === delItem.index

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }

        contentItem: RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            spacing: 8

            Text {
                Layout.fillWidth: true
                text: delItem.resolvedText
                font.family: Theme.fontSans
                font.pixelSize: 14
                font.weight: (delItem.highlighted || delItem.isSelected) ? Font.Bold : Font.Normal
                color: delItem.isSelected
                    ? Theme.primary
                    : (delItem.highlighted ? Theme.ink : Theme.body)
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }

            Text {
                visible: delItem.isSelected
                text: "✓"
                font.family: Theme.fontSans
                font.pixelSize: 14
                font.weight: Font.Bold
                color: Theme.primary
            }
        }

        background: Rectangle {
            radius: 5
            color: delItem.highlighted ? Theme.surfacePressed : "transparent"
        }
    }
}
