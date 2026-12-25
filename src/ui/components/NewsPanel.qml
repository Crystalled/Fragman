pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

// What the last version brought. Opens once after an update, see kNewsEdition in AppCoreWindow.cpp.
StagePanel {
    id: panel

    readonly property var news: [
        { title: qsTr("Klipleri birleştir"), text: qsTr("Klipler sayfasında birkaç klip seç, sıraya koy, tek video yap.") },
        { title: qsTr("Sürükleyip bırak"), text: qsTr("Klibi tutup masaüstüne, tarayıcıya ya da Discord’a taşı.") },
        { title: qsTr("Boşluk ile 2x"), text: qsTr("İzlerken boşluk tuşunu basılı tut, bırakınca normal hıza döner.") },
        { title: qsTr("Oyuna özel ayar"), text: qsTr("Her oyun için ayrı klip süresi, kalite ve ses seç.") },
        { title: qsTr("İki kat uzun klip"), text: qsTr("İkinci kısayol, seçtiğin sürenin iki katını kaydeder.") },
        { title: qsTr("Sesler isim isim"), text: qsTr("Düzenleyicide kanallar Discord, Spotify ve oyun adıyla görünür.") },
        { title: qsTr("Geri Dönüşüm Kutusu"), text: qsTr("Silinen klipler artık oraya gider, geri alabilirsin.") }
    ]

    width: Math.min(560, parent ? parent.width - 48 : 560)
    height: Math.min(implicitHeight, parent ? parent.height - 80 : 700)

    contentItem: ColumnLayout {
        spacing: 16

        Text {
            text: qsTr("Yenilikler")
            font: appCore.titleFont(30)
            color: Theme.ink
        }

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitHeight: list.implicitHeight
            contentHeight: list.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: DarkScrollBar {}

            Column {
                id: list
                width: parent.width - 12
                spacing: 14

                Repeater {
                    model: panel.news

                    delegate: Column {
                        id: entry

                        required property var modelData

                        width: list.width
                        spacing: 1

                        Text {
                            text: entry.modelData.title
                            font.family: Theme.fontSans
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                            color: Theme.ink
                        }
                        Text {
                            width: parent.width
                            text: entry.modelData.text
                            wrapMode: Text.WordWrap
                            font.family: Theme.fontSans
                            font.pixelSize: 14
                            color: Theme.mute
                        }
                    }
                }
            }
        }

        StageButton {
            Layout.alignment: Qt.AlignRight
            primary: true
            text: qsTr("Tamam")
            onClicked: panel.close()
        }
    }
}
