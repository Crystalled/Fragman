pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Fragman.UI

Rectangle {
    id: control

    property var options: []
    property var currentValue: ""
    property int controlRadius: 8
    property int itemHeight: 38
    property bool pillMode: true
    property int horizontalPad: 28
    signal selected(var value)
    signal chosenAgain()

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
    implicitWidth: rowLayout.implicitWidth
    radius: pillMode ? Theme.pillRadius : controlRadius
    color: "transparent"

    RowLayout {
        id: rowLayout
        anchors.fill: parent
        spacing: 4

        Repeater {
            model: control.options

            delegate: Rectangle {
                id: segItem

                required property var modelData
                readonly property bool active: segItem.modelData.value === control.currentValue

                Layout.preferredHeight: control.itemHeight
                Layout.preferredWidth: labelText.implicitWidth + control.horizontalPad
                radius: control.pillMode ? Theme.pillRadius : Math.max(4, control.controlRadius - 2)
                color: segItem.active
                    ? Theme.primary
                    : (segMouse.containsMouse ? Theme.glassHover : Theme.chip)

                Behavior on color {
                    ColorAnimation { duration: Theme.animFast }
                }

                Text {
                    id: labelText
                    textFormat: Text.PlainText
                    anchors.centerIn: parent
                    text: segItem.modelData.label
                    font.family: Theme.fontSans
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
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
                        } else {
                            control.chosenAgain()
                        }
                    }
                }
            }
        }
    }
}
