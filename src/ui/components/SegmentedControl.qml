pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import ClipStudio.UI

Rectangle {
    id: control

    property var options: []
    property var currentValue: ""
    property int controlRadius: 8
    property int itemHeight: 34
    property bool pillMode: true
    property int horizontalPad: 22
    signal selected(var value)

    readonly property bool visualFocus: control.activeFocus

    function step(delta) {
        var i = 0
        for (i = 0; i < control.options.length; ++i) {
            if (control.options[i].value === control.currentValue) {
                if (control.options[i + delta] !== undefined)
                    control.selected(control.options[i + delta].value)
                return
            }
        }
        if (control.options.length > 0)
            control.selected(control.options[0].value)
    }

    activeFocusOnTab: control.enabled
    Keys.onLeftPressed: control.step(-1)
    Keys.onRightPressed: control.step(1)

    implicitHeight: itemHeight
    implicitWidth: rowLayout.implicitWidth + 6
    radius: pillMode ? Theme.pillRadius : controlRadius
    color: Theme.surfaceElevated

    RowLayout {
        id: rowLayout
        anchors.fill: parent
        anchors.margins: 3
        spacing: 2

        Repeater {
            model: control.options

            delegate: Rectangle {
                id: segItem

                required property var modelData
                readonly property bool active: segItem.modelData.value === control.currentValue

                Layout.preferredHeight: control.itemHeight - 6
                Layout.preferredWidth: labelText.implicitWidth + control.horizontalPad
                radius: control.pillMode ? Theme.pillRadius : Math.max(4, control.controlRadius - 2)
                color: segItem.active
                    ? Theme.ink
                    : (segMouse.containsMouse ? Theme.surfaceRaised : "transparent")

                Behavior on color {
                    ColorAnimation { duration: Theme.animFast }
                }

                Text {
                    id: labelText
                    anchors.centerIn: parent
                    text: segItem.modelData.label
                    font.family: Theme.fontSans
                    font.pixelSize: 12
                    font.weight: segItem.active ? Font.Bold : Font.Medium
                    color: segItem.active
                        ? Theme.textOnPrimary
                        : (segMouse.containsMouse ? Theme.ink : Theme.mute)

                    Behavior on color {
                        ColorAnimation { duration: Theme.animFast }
                    }
                }

                MouseArea {
                    id: segMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        if (!segItem.active) {
                            control.selected(segItem.modelData.value)
                        }
                    }
                }
            }
        }
    }
}
