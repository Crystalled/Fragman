pragma ComponentBehavior: Bound

import QtQuick
import ClipStudio.UI

StageButton {
    id: button

    property bool confirming: false

    signal confirmed()

    glyph: "trash"
    danger: button.confirming
    text: button.confirming ? qsTr("Silmeyi onayla") : ""
    tip: button.confirming ? "" : qsTr("Sil")
    onClicked: {
        if (configManager.confirmBeforeDelete && !button.confirming) {
            button.confirming = true
            resetTimer.restart()
            return
        }
        button.confirming = false
        button.confirmed()
    }

    Timer {
        id: resetTimer
        interval: 3000
        onTriggered: button.confirming = false
    }
}
