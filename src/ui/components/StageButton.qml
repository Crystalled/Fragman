pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import Fragman.UI

Button {
    id: control

    property string glyph: ""
    property bool primary: false
    property bool solid: false
    property bool danger: false
    property string tip: ""
    readonly property color contentColor: !control.enabled && !control.primary
        ? Theme.faint
        : (control.primary ? Theme.textOnPrimary : (control.danger ? Theme.statusDanger : Theme.ink))

    implicitHeight: 42
    implicitWidth: control.text.length > 0 ? Math.ceil(contentRow.implicitWidth) + 34 : implicitHeight
    padding: 0
    focusPolicy: Qt.TabFocus

    HoverHandler {
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    DarkToolTip {
        targetHovered: control.hovered && control.tip.length > 0
        preferAbove: true
        text: control.tip
    }

    contentItem: Item {
        Row {
            id: contentRow
            anchors.centerIn: parent
            spacing: 9

            GlyphIcon {
                visible: control.glyph.length > 0
                anchors.verticalCenter: parent.verticalCenter
                name: control.glyph
                tint: control.contentColor
            }

            Text {
                textFormat: Text.PlainText
                visible: control.text.length > 0
                anchors.verticalCenter: parent.verticalCenter
                text: control.text
                font.family: Theme.fontSans
                font.pixelSize: control.height < 30 ? 13 : (control.height < 40 ? 14 : 15)
                font.weight: Font.DemiBold
                color: control.contentColor
            }
        }
    }

    background: Rectangle {
        radius: Theme.pillRadius
        color: {
            if (control.primary)
                return control.down ? Theme.primaryPressed : (control.hovered ? Theme.primaryHover : Theme.primary)
            if (control.solid)
                return control.down ? Theme.surfacePressed : (control.hovered ? Theme.surfaceRaised : Qt.rgba(0.027, 0.027, 0.031, 0.85))
            return control.down ? Theme.glassPressed : (control.hovered ? Theme.glassHover : Theme.glass)
        }
    }
}
