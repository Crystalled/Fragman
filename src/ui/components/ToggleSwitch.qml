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

    implicitWidth: 46
    implicitHeight: 26

    Rectangle {
        anchors.fill: parent
        radius: 13
        color: !control.enabled
            ? Theme.surfaceRaised
            : (control.checked
                ? (mouseArea.containsMouse ? Theme.primaryHover : Theme.primary)
                : (mouseArea.containsMouse ? Theme.surfacePressed : Theme.hairlineStrong))

        Rectangle {
            width: 20
            height: 20
            radius: 10
            y: 3
            x: control.checked ? parent.width - width - 3 : 3
            color: !control.enabled
                ? Theme.faint
                : (control.checked ? Theme.textOnPrimary : Theme.mute)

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
