import QtQuick
import Fragman.UI

// Asks before something is deleted.
StagePanel {
    id: panel

    property int count: 0
    property bool permanent: false
    property var action: null

    function ask(count, permanent, action) {
        panel.count = count
        panel.permanent = permanent
        panel.action = action
        panel.open()
        confirmButton.forceActiveFocus()
    }

    function accept() {
        const action = panel.action
        panel.close()
        if (action)
            action()
    }

    objectName: "confirmPanel"
    width: Math.min(440, parent ? parent.width - 48 : 440)
    onClosed: panel.action = null

    contentItem: Column {
        spacing: 16

        Text {
            textFormat: Text.PlainText
            width: parent.width
            text: panel.permanent
                ? (panel.count === 1 ? qsTr("1 öğe kalıcı olarak silinsin mi?") : qsTr("%1 öğe kalıcı olarak silinsin mi?").arg(panel.count))
                : (panel.count === 1 ? qsTr("1 öğe silinsin mi?") : qsTr("%1 öğe silinsin mi?").arg(panel.count))
            wrapMode: Text.WordWrap
            font: appCore.titleFont(28)
            color: Theme.ink
        }

        Text {
            textFormat: Text.PlainText
            width: parent.width
            text: panel.permanent
                ? qsTr("Dosyalar diskten kaldırılır, bu işlem geri alınamaz.")
                : qsTr("Çöp kutusuna taşınır, %1 gün içinde geri yüklenebilir.").arg(libraryModel.trashDays)
            wrapMode: Text.WordWrap
            font.family: Theme.fontSans
            font.pixelSize: 15
            color: Theme.mute
        }

        Row {
            anchors.right: parent.right
            spacing: 8

            StageButton {
                text: qsTr("Vazgeç")
                onClicked: panel.close()
                Keys.onReturnPressed: panel.close()
                Keys.onEnterPressed: panel.close()
            }
            StageButton {
                id: confirmButton
                objectName: "confirmButton"
                danger: true
                text: panel.permanent ? qsTr("Kalıcı olarak sil") : qsTr("Sil")
                onClicked: panel.accept()
                Keys.onReturnPressed: panel.accept()
                Keys.onEnterPressed: panel.accept()
            }
        }
    }
}
