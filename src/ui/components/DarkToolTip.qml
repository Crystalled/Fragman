pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import Fragman.UI

Popup {
    id: tip

    property bool targetHovered: false
    property string text: ""
    property int delayMs: 420
    property bool preferAbove: false

    modal: false
    focus: false
    padding: 0
    margins: 8
    closePolicy: Popup.NoAutoClose
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: preferAbove
        ? (-height - 8)
        : (parent ? parent.height + 8 : 0)

    onTargetHoveredChanged: {
        if (!targetHovered) {
            tip.close()
        }
    }

    onTextChanged: {
        if (text.length === 0) {
            tip.close()
        }
    }

    Timer {
        interval: tip.delayMs
        repeat: false
        running: tip.targetHovered && tip.text.length > 0 && !tip.opened
        onTriggered: {
            if (tip.targetHovered && tip.text.length > 0) {
                tip.open()
            }
        }
    }

    enter: Transition {
        NumberAnimation {
            property: "opacity"
            from: 0.0
            to: 1.0
            duration: Theme.animFast
        }
    }

    contentItem: Item {
        implicitWidth: tipText.implicitWidth + 18
        implicitHeight: tipText.implicitHeight + 10

        Text {
            id: tipText
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: tip.text
            font.family: Theme.fontSans
            font.pixelSize: 11
            font.weight: Font.Medium
            color: Theme.ink
        }
    }

    background: Rectangle {
        radius: 6
        color: Theme.surfaceRaised
        border.width: Theme.borderWidth
        border.color: Theme.hairlineStrong
    }
}
