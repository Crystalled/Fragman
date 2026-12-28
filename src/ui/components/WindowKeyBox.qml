import QtQuick
import Fragman.UI

// Like KeyBox, for the keys that only work inside the window.
Rectangle {
    id: box

    property string action: ""
    property string keys: ""
    property bool conflicted: false
    readonly property bool capturing: box.activeFocus

    implicitHeight: 32
    implicitWidth: Math.max(138, keyText.implicitWidth + 28)
    radius: Theme.pillRadius
    color: box.capturing || keyMouse.containsMouse ? Theme.surfaceRaised : Theme.surfaceHover
    border.width: (box.capturing || box.conflicted) ? 1 : 0
    border.color: box.capturing ? Theme.primary : Theme.statusWarning

    // Without this the key would run what it is bound to now.
    Keys.onShortcutOverride: function(event) { event.accepted = true }
    Keys.onPressed: function(event) {
        event.accepted = true
        if (event.isAutoRepeat)
            return
        if (event.key === Qt.Key_Escape) {
            windowKeys.clear(box.action)
            box.focus = false
        } else if (windowKeys.assign(box.action, event.key, event.modifiers)) {
            box.focus = false
        }
    }

    Text {
        id: keyText
        textFormat: Text.PlainText
        anchors.centerIn: parent
        text: box.capturing ? qsTr("Tuşa basın, Esc kaldırır") : box.keys || qsTr("Yok")
        font: appCore.monoFont(12, false, 0.0, true)
        color: box.capturing
            ? Theme.primary
            : (box.conflicted ? Theme.statusWarning : (box.keys.length > 0 ? Theme.ink : Theme.mute))
    }

    MouseArea {
        id: keyMouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            if (box.capturing)
                box.focus = false
            else
                box.forceActiveFocus()
        }
    }
}
