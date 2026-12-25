pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import Fragman.UI

// Says which game the chosen clips belong to.
StagePanel {
    id: panel

    property var ids: []
    property var games: []

    signal accepted(var ids, string game)

    function show(ids) {
        panel.ids = ids
        nameField.text = ""
        panel.open()
        nameField.forceActiveFocus()
    }

    function choose(game) {
        panel.accepted(panel.ids, game)
        panel.close()
    }

    width: Math.min(460, parent ? parent.width - 48 : 460)

    contentItem: Column {
        spacing: 16

        Text {
            text: qsTr("Hangi oyun?")
            font: appCore.titleFont(28)
            color: Theme.ink
        }

        Flickable {
            visible: panel.games.length > 0
            width: parent.width
            height: Math.min(contentHeight, 200)
            contentHeight: choices.height
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: DarkScrollBar {}

            Flow {
                id: choices
                width: parent.width - 12
                spacing: 8

                Repeater {
                    model: panel.games

                    StageButton {
                        required property string modelData
                        implicitHeight: 36
                        text: modelData
                        onClicked: panel.choose(modelData)
                    }
                }
            }
        }

        TextField {
            id: nameField
            objectName: "gameName"
            width: parent.width
            height: 40
            leftPadding: 12
            rightPadding: 12
            maximumLength: 120
            placeholderText: panel.games.length > 0 ? qsTr("Başka bir oyun yaz") : qsTr("Oyunun adını yaz")
            placeholderTextColor: Theme.faint
            font.family: Theme.fontSans
            font.pixelSize: 15
            color: Theme.ink
            verticalAlignment: TextInput.AlignVCenter
            selectByMouse: true
            selectionColor: Theme.primary
            selectedTextColor: Theme.textOnPrimary
            onAccepted: if (text.trim().length > 0) panel.choose(text.trim())

            background: Rectangle {
                radius: Theme.pillRadius
                color: Theme.surfaceElevated
                border.width: nameField.activeFocus ? 1 : 0
                border.color: Theme.primary
            }
        }

        Row {
            anchors.right: parent.right
            spacing: 8

            StageButton {
                implicitHeight: 40
                text: qsTr("Vazgeç")
                onClicked: panel.close()
            }
            StageButton {
                implicitHeight: 40
                primary: true
                enabled: nameField.text.trim().length > 0
                opacity: enabled ? 1 : 0.35
                text: qsTr("Kaydet")
                onClicked: panel.choose(nameField.text.trim())
            }
        }
    }
}
