import QtQuick
import Fragman.UI

// Shows the keys of a shortcut, a click waits for new ones.
Rectangle {
    id: box

    property int action: 0
    property string sequence: ""
    property bool conflicted: false
    readonly property bool capturing: appCore.hotkeyCaptureActive && appCore.hotkeyCaptureAction === box.action
    readonly property string keys: box.keyLabel(box.sequence)

    function keyLabel(sequence) {
        return Qt.platform.os === "windows" ? sequence : String(sequence).replace(/\bWin\b/g, "Meta")
    }

    function win32VkToken(vk) {
        if ((vk >= 0x41 && vk <= 0x5A) || (vk >= 0x30 && vk <= 0x39))
            return String.fromCharCode(vk)
        if (vk >= 0x70 && vk <= 0x87)
            return "F" + (vk - 0x70 + 1)
        if (vk >= 0x60 && vk <= 0x69)
            return "Num" + (vk - 0x60)

        switch (vk) {
        case 0x2C: return "Print"
        case 0x08: return "Backspace"
        case 0x09: return "Tab"
        case 0x0D: return "Enter"
        case 0x13: return "Pause"
        case 0x14: return "CapsLock"
        case 0x20: return "Space"
        case 0x21: return "PageUp"
        case 0x22: return "PageDown"
        case 0x23: return "End"
        case 0x24: return "Home"
        case 0x25: return "Left"
        case 0x26: return "Up"
        case 0x27: return "Right"
        case 0x28: return "Down"
        case 0x2D: return "Insert"
        case 0x2E: return "Delete"
        case 0x5D: return "Menu"
        case 0x6A: return "NumMul"
        case 0x6B: return "NumAdd"
        case 0x6D: return "NumSub"
        case 0x6E: return "NumDec"
        case 0x6F: return "NumDiv"
        case 0x90: return "NumLock"
        case 0x91: return "ScrollLock"
        case 0xBA: return "Semicolon"
        case 0xBB: return "Equals"
        case 0xBC: return "Comma"
        case 0xBD: return "Minus"
        case 0xBE: return "Period"
        case 0xBF: return "Slash"
        case 0xC0: return "Grave"
        case 0xDB: return "BracketLeft"
        case 0xDC: return "Backslash"
        case 0xDD: return "BracketRight"
        case 0xDE: return "Quote"
        case 0xDF: return "Oem8"
        case 0xE2: return "Oem102"
        default: break
        }

        if (vk >= 0x08 && vk <= 0xFE) {
            let hex = vk.toString(16).toUpperCase()
            return "VK_" + (hex.length < 2 ? "0" + hex : hex)
        }
        return ""
    }

    function isModifier(key) {
        return [Qt.Key_Control, Qt.Key_Shift, Qt.Key_Alt, Qt.Key_AltGr, Qt.Key_Meta, Qt.Key_Super_L,
                Qt.Key_Super_R, Qt.Key_Hyper_L, Qt.Key_Hyper_R].indexOf(key) >= 0
    }

    function buildKeySequence(event) {
        if (box.isModifier(event.key))
            return ""

        var parts = []
        var keyName = ""
        var isKeypad = (event.modifiers & Qt.KeypadModifier) !== 0
        if (event.modifiers & Qt.ControlModifier)
            parts.push("Ctrl")
        if (event.modifiers & Qt.AltModifier)
            parts.push("Alt")
        if (event.modifiers & Qt.ShiftModifier)
            parts.push("Shift")
        if (event.modifiers & Qt.MetaModifier)
            parts.push("Win")

        if (event.key === Qt.Key_Print || event.key === Qt.Key_SysReq || (Qt.platform.os === "windows" && event.nativeVirtualKey === 0x2C)) {
            keyName = "Print"
        } else if (isKeypad) {
            if (event.key >= Qt.Key_0 && event.key <= Qt.Key_9) {
                keyName = "Num" + (event.key - Qt.Key_0)
            } else if (event.key === Qt.Key_Insert) {
                keyName = "Num0"
            } else if (event.key === Qt.Key_End) {
                keyName = "Num1"
            } else if (event.key === Qt.Key_Down) {
                keyName = "Num2"
            } else if (event.key === Qt.Key_PageDown) {
                keyName = "Num3"
            } else if (event.key === Qt.Key_Left) {
                keyName = "Num4"
            } else if (event.key === Qt.Key_Clear) {
                keyName = "Num5"
            } else if (event.key === Qt.Key_Right) {
                keyName = "Num6"
            } else if (event.key === Qt.Key_Home) {
                keyName = "Num7"
            } else if (event.key === Qt.Key_Up) {
                keyName = "Num8"
            } else if (event.key === Qt.Key_PageUp) {
                keyName = "Num9"
            } else if (event.key === Qt.Key_Plus) {
                keyName = "NumAdd"
            } else if (event.key === Qt.Key_Minus) {
                keyName = "NumSub"
            } else if (event.key === Qt.Key_Asterisk) {
                keyName = "NumMul"
            } else if (event.key === Qt.Key_Slash) {
                keyName = "NumDiv"
            } else if (event.key === Qt.Key_Period || event.key === Qt.Key_Comma || event.key === Qt.Key_Delete) {
                keyName = "NumDec"
            } else if (event.key === Qt.Key_Enter || event.key === Qt.Key_Return) {
                keyName = "Enter"
            }
        }

        if (keyName.length === 0) {
            if (event.key >= Qt.Key_A && event.key <= Qt.Key_Z) {
                keyName = String.fromCharCode(event.key)
            } else if (event.key >= Qt.Key_0 && event.key <= Qt.Key_9) {
                keyName = String.fromCharCode(event.key)
            } else if (event.key >= Qt.Key_F1 && event.key <= Qt.Key_F24) {
                keyName = "F" + (event.key - Qt.Key_F1 + 1)
            } else if (event.key === Qt.Key_Space) {
                keyName = "Space"
            } else if (event.key === Qt.Key_Tab) {
                keyName = "Tab"
            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                keyName = "Enter"
            } else if (event.key === Qt.Key_Backspace) {
                keyName = "Backspace"
            } else if (event.key === Qt.Key_Insert) {
                keyName = "Insert"
            } else if (event.key === Qt.Key_Delete) {
                keyName = "Delete"
            } else if (event.key === Qt.Key_Home) {
                keyName = "Home"
            } else if (event.key === Qt.Key_End) {
                keyName = "End"
            } else if (event.key === Qt.Key_PageUp) {
                keyName = "PageUp"
            } else if (event.key === Qt.Key_PageDown) {
                keyName = "PageDown"
            } else if (event.key === Qt.Key_Left) {
                keyName = "Left"
            } else if (event.key === Qt.Key_Up) {
                keyName = "Up"
            } else if (event.key === Qt.Key_Right) {
                keyName = "Right"
            } else if (event.key === Qt.Key_Down) {
                keyName = "Down"
            } else if (event.key === Qt.Key_Pause) {
                keyName = "Pause"
            } else if (event.key === Qt.Key_CapsLock) {
                keyName = "CapsLock"
            } else if (event.key === Qt.Key_ScrollLock) {
                keyName = "ScrollLock"
            } else if (event.key === Qt.Key_NumLock) {
                keyName = "NumLock"
            } else if (event.key === Qt.Key_Menu) {
                keyName = "Menu"
            } else if (event.key === Qt.Key_Semicolon) {
                keyName = "Semicolon"
            } else if (event.key === Qt.Key_Equal || event.key === Qt.Key_Plus) {
                keyName = "Equals"
            } else if (event.key === Qt.Key_Comma) {
                keyName = "Comma"
            } else if (event.key === Qt.Key_Minus) {
                keyName = "Minus"
            } else if (event.key === Qt.Key_Period) {
                keyName = "Period"
            } else if (event.key === Qt.Key_Slash) {
                keyName = "Slash"
            } else if (event.key === Qt.Key_QuoteLeft) {
                keyName = "Grave"
            } else if (event.key === Qt.Key_BracketLeft) {
                keyName = "BracketLeft"
            } else if (event.key === Qt.Key_Backslash) {
                keyName = "Backslash"
            } else if (event.key === Qt.Key_BracketRight) {
                keyName = "BracketRight"
            } else if (event.key === Qt.Key_Apostrophe) {
                keyName = "Quote"
            } else if (event.key === Qt.Key_Less) {
                keyName = "Oem102"
            } else if (Qt.platform.os === "windows" && event.nativeVirtualKey && event.nativeVirtualKey > 0) {
                keyName = box.win32VkToken(event.nativeVirtualKey)
            }
        }

        if (keyName.length === 0)
            return ""
        parts.push(keyName)
        return parts.join("+")
    }

    function buildMouseSequence(button, modifiers) {
        var parts = []
        if (modifiers & Qt.ControlModifier)
            parts.push("Ctrl")
        if (modifiers & Qt.AltModifier)
            parts.push("Alt")
        if (modifiers & Qt.ShiftModifier)
            parts.push("Shift")
        if (modifiers & Qt.MetaModifier)
            parts.push("Win")

        if (button === Qt.MiddleButton)
            parts.push("Mouse3")
        else if (button === Qt.BackButton)
            parts.push("Mouse4")
        else if (button === Qt.ForwardButton)
            parts.push("Mouse5")
        else
            return ""

        return parts.join("+")
    }

    function take(event) {
        const sequence = box.buildKeySequence(event)
        if (sequence.length > 0)
            appCore.updateHotkey(box.action, sequence)
        else if (!box.isModifier(event.key) && !event.isAutoRepeat)
            appCore.showOsdNotification(qsTr("Bu tuş kısayol olamıyor"), "", "error")
    }

    implicitHeight: 32
    implicitWidth: Math.max(138, keyText.implicitWidth + 28)
    radius: Theme.pillRadius
    color: box.capturing || keyMouse.containsMouse ? Theme.surfaceRaised : Theme.surfaceHover
    border.width: (box.capturing || box.conflicted) ? 1 : 0
    border.color: box.capturing ? Theme.primary : (box.conflicted ? Theme.statusWarning : "transparent")

    onCapturingChanged: if (box.capturing) sink.forceActiveFocus()
    Component.onDestruction: {
        if (appCore && appCore.hotkeyCaptureActive && appCore.hotkeyCaptureAction === box.action)
            appCore.cancelHotkeyCapture()
    }

    Item {
        id: sink

        Keys.onPressed: function(event) {
            if (!box.capturing)
                return
            event.accepted = true
            if (event.key === Qt.Key_Escape && (event.modifiers & ~Qt.KeypadModifier) === 0) {
                appCore.clearHotkey(box.action)
                return
            }
            if (!appCore.nativeHotkeyCaptureSupported)
                box.take(event)
        }

        Keys.onReleased: function(event) {
            if (!box.capturing)
                return
            event.accepted = true
            if (!appCore.nativeHotkeyCaptureSupported &&
                (event.key === Qt.Key_Print || event.key === Qt.Key_SysReq || (Qt.platform.os === "windows" && event.nativeVirtualKey === 0x2C)))
                box.take(event)
        }
    }

    Text {
        id: keyText
        textFormat: Text.PlainText
        anchors.centerIn: parent
        text: box.capturing
            ? (appCore.hotkeyCapturePreview.length > 0
                ? box.keyLabel(appCore.hotkeyCapturePreview)
                : qsTr("Tuşa basın, Esc kaldırır"))
            : box.keys || qsTr("Yok")
        font: appCore.monoFont(12, false, 0.0, true)
        color: box.capturing
            ? Theme.primary
            : (box.conflicted ? Theme.statusWarning : (box.keys.length > 0 ? Theme.ink : Theme.mute))
    }

    MouseArea {
        id: keyMouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.BackButton | Qt.ForwardButton
        cursorShape: Qt.PointingHandCursor
        onClicked: function(mouse) {
            if (mouse.button !== Qt.LeftButton) {
                const sequence = box.buildMouseSequence(mouse.button, mouse.modifiers)
                if (appCore.hotkeyCaptureActive && !appCore.nativeHotkeyCaptureSupported && sequence.length > 0)
                    appCore.updateHotkey(appCore.hotkeyCaptureAction, sequence)
            } else if (box.capturing) {
                appCore.cancelHotkeyCapture()
            } else {
                appCore.beginHotkeyCapture(box.action)
            }
        }
    }
}
