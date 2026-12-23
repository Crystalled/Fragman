pragma ComponentBehavior: Bound

import QtQuick
import ClipStudio.UI

Item {
    id: control

    property bool checked: false
    signal toggled(bool value)

    readonly property bool visualFocus: control.activeFocus
    readonly property real radius: height * 0.5

    activeFocusOnTab: control.enabled
    Keys.onSpacePressed: control.toggled(!control.checked)
    Keys.onReturnPressed: control.toggled(!control.checked)

    implicitWidth: 44
    implicitHeight: 24

    Rectangle {
        anchors.fill: parent
        radius: 12
        color: !control.enabled
            ? Theme.surfaceRaised
            : (control.checked
                ? (mouseArea.containsMouse ? Theme.primaryHover : Theme.primary)
                : (mouseArea.containsMouse ? "#4A4A4A" : Theme.hairlineStrong))

        Rectangle {
            width: 18
            height: 18
            radius: 9
            y: 3
            x: control.checked ? parent.width - width - 3 : 3
            color: !control.enabled
                ? Theme.faint
                : (control.checked ? Theme.ink : Theme.mute)

            Behavior on x {
                NumberAnimation { duration: 110; easing.type: Easing.OutCubic }
            }
        }
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        enabled: control.enabled
        hoverEnabled: true
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: control.toggled(!control.checked)
    }
}
