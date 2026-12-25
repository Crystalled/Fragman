pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

// Collects what is needed to look into a problem and hands it to the bug form on GitHub or to the mail program.
StagePanel {
    id: panel

    property bool copied: false
    property bool detailsShown: false
    property string details: ""
    readonly property string what: whatField.text.trim()

    function show() {
        panel.copied = false
        panel.detailsShown = false
        panel.details = appCore.problemReport("")
        whatField.text = ""
        panel.open()
        whatField.forceActiveFocus()
    }

    width: Math.min(620, parent ? parent.width - 48 : 620)
    height: Math.min(implicitHeight, parent ? parent.height - 60 : 700)

    component Note: Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        font.family: Theme.fontSans
        font.pixelSize: 14
        color: Theme.mute
    }

    contentItem: ColumnLayout {
        spacing: 14

        Text {
            text: qsTr("Sorun bildir")
            font: appCore.titleFont(30)
            color: Theme.ink
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 128
            radius: Theme.pillRadius
            color: Theme.surfaceElevated
            border.width: whatField.activeFocus ? 1 : 0
            border.color: Theme.primary

            Flickable {
                anchors.fill: parent
                anchors.margins: 2
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: DarkScrollBar {}

                TextArea.flickable: TextArea {
                    id: whatField
                    objectName: "reportText"

                    readonly property int longest: 600

                    leftPadding: 12
                    rightPadding: 14
                    topPadding: 10
                    bottomPadding: 10
                    placeholderText: qsTr("Sorunun ne olduğu ve hangi durumda ortaya çıktığı")
                    placeholderTextColor: Theme.faint
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText
                    font.family: Theme.fontSans
                    font.pixelSize: 15
                    color: Theme.ink
                    selectByMouse: true
                    selectionColor: Theme.primary
                    selectedTextColor: Theme.textOnPrimary
                    background: null
                    KeyNavigation.priority: KeyNavigation.BeforeItem
                    KeyNavigation.tab: openButton
                    onTextChanged: {
                        panel.copied = false
                        if (length > longest)
                            remove(longest, length)
                    }
                }
            }
        }

        Note {
            text: qsTr("Rapora sürüm, donanım ve uygulama günlüğü eklenir. Kullanıcı adı çıkarılır; klip ve görüntüler paylaşılmaz.")
        }

        StageButton {
            objectName: "reportDetails"
            implicitHeight: 34
            text: panel.detailsShown ? qsTr("Eklenenleri gizle") : qsTr("Eklenenleri göster")
            onClicked: panel.detailsShown = !panel.detailsShown
        }

        Rectangle {
            visible: panel.detailsShown
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 200
            radius: Theme.pillRadius
            color: Theme.canvas

            Flickable {
                id: detailsArea
                anchors.fill: parent
                anchors.margins: 10
                contentHeight: detailsText.height
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: DarkScrollBar {}

                Text {
                    id: detailsText
                    width: detailsArea.width - 12
                    text: panel.details
                    textFormat: Text.PlainText
                    wrapMode: Text.WrapAnywhere
                    font: appCore.monoFont(12)
                    color: Theme.mute
                }
            }
        }

        Note {
            text: appCore.reportMailAvailable
                ? qsTr("Rapor GitHub üzerinden veya e-posta ile gönderilebilir. GitHub’da herkese açık olarak yayımlanır ve hesap gerektirir; e-postayı yalnızca geliştirici görür.")
                : qsTr("Rapor GitHub’da herkese açık olarak yayımlanır ve hesap gerektirir.")
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 4
            spacing: 8

            StageButton {
                objectName: "reportCopy"
                enabled: panel.what.length > 0
                opacity: enabled ? 1 : 0.6
                glyph: panel.copied ? "check" : "copy"
                text: panel.copied ? qsTr("Kopyalandı") : qsTr("Raporu kopyala")
                onClicked: {
                    clipMedia.copyText(appCore.problemReport(panel.what))
                    panel.copied = true
                }
            }
            Item { Layout.fillWidth: true }
            StageButton {
                text: qsTr("Vazgeç")
                onClicked: panel.close()
            }
            StageButton {
                objectName: "reportMail"
                visible: appCore.reportMailAvailable
                enabled: panel.what.length > 0
                opacity: enabled ? 1 : 0.6
                text: qsTr("E-posta gönder")
                onClicked: {
                    appCore.mailProblemReport(panel.what)
                    panel.close()
                }
            }
            StageButton {
                id: openButton
                objectName: "reportOpen"
                primary: true
                enabled: panel.what.length > 0
                opacity: enabled ? 1 : 0.6
                text: qsTr("GitHub’da aç")
                onClicked: {
                    appCore.openProblemReport(panel.what)
                    panel.close()
                }
            }
        }
    }
}
