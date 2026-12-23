pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import ClipStudio.UI

ScrollBar {
    id: bar

    policy: ScrollBar.AsNeeded
    minimumSize: 0.08
    implicitWidth: 10
    padding: 2
    opacity: (bar.size >= 1.0 || bar.size <= 0.0)
        ? 0.0
        : ((bar.hovered || bar.pressed) ? 0.95 : 0.55)

    Behavior on opacity {
        NumberAnimation { duration: Theme.animNormal }
    }

    contentItem: Rectangle {
        implicitWidth: 6
        implicitHeight: 48
        radius: 3
        color: bar.pressed
            ? Theme.primary
            : (bar.hovered ? "#727272" : Theme.hairlineStrong)

        Behavior on color {
            ColorAnimation { duration: Theme.animFast }
        }
    }

    background: Item {}
}
