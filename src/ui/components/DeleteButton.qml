pragma ComponentBehavior: Bound

import QtQuick
import Fragman.UI

StageButton {
    id: button

    property bool confirming: false
    // For good, not into the trash. Asks whatever the setting says.
    property bool permanent: false

    signal confirmed()

    glyph: "trash"
    danger: button.confirming
    text: button.confirming ? qsTr("Silmeyi onayla") : ""
    tip: button.confirming ? "" : button.permanent ? qsTr("Kalıcı olarak sil") : qsTr("Sil")
    onClicked: {
        if ((button.permanent || configManager.confirmBeforeDelete) && !button.confirming) {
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
