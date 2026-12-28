pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import Fragman.UI

ComboBox {
    id: combo

    // Shows every option in the font it names.
    property bool fontPreview: false
    property int maxPopupHeight: 240
    property bool boldDisplay: false
    readonly property bool popupScrolls: popupList.contentHeight > combo.maxPopupHeight

    implicitHeight: 38
    leftPadding: 14
    rightPadding: 30
    wheelEnabled: false

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    contentItem: Text {
        textFormat: Text.PlainText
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
        y: combo.height + 6
        width: combo.width
        padding: 5
        margins: 6

        contentItem: ListView {
            id: popupList
            clip: true
            spacing: 2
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
            radius: Theme.pillRadius + 2
            color: Theme.surfaceCard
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

        width: ListView.view ? ListView.view.width - (combo.popupScrolls ? 14 : 0) : 0
        height: 32
        highlighted: combo.highlightedIndex === delItem.index

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }

        topPadding: 0
        bottomPadding: 0
        leftPadding: 9
        rightPadding: 9

        contentItem: Item {
            Text {
                textFormat: Text.PlainText
                anchors.left: parent.left
                anchors.right: tick.visible ? tick.left : parent.right
                anchors.rightMargin: tick.visible ? 8 : 0
                anchors.verticalCenter: parent.verticalCenter
                text: delItem.resolvedText
                font.family: combo.fontPreview ? delItem.modelData[combo.valueRole] : Theme.fontSans
                font.pixelSize: 14
                font.weight: delItem.isSelected ? Font.DemiBold : Font.Medium
                color: delItem.isSelected
                    ? Theme.primary
                    : (delItem.highlighted ? Theme.ink : Theme.body)
                elide: Text.ElideRight
            }

            GlyphIcon {
                id: tick
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: delItem.isSelected
                name: "check"
                tint: Theme.primary
            }
        }

        background: Rectangle {
            radius: Theme.pillRadius
            color: delItem.highlighted ? Theme.surfaceRaised : "transparent"
        }
    }
}
