pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

// What the last version brought. Opens once after an update, see kNewsEdition in AppCoreWindow.cpp.
StagePanel {
    id: panel

    readonly property var news: [
        {
            title: qsTr("Yeni özellikler"),
            entries: [
                { title: qsTr("Klip birleştirme"), text: qsTr("Seçilen klipler istenen sırayla tek bir videoda birleştirilebilir.") },
                { title: qsTr("Çöp kutusu"), text: qsTr("Silinen klipler ve görüntüler 30 gün saklanır, bu süre içinde geri yüklenebilir.") },
                { title: qsTr("Uzun klip kaydı"), text: qsTr("Ayrı bir kısayol, ayarlanan sürenin iki katı uzunluğunda klip kaydeder.") },
                { title: qsTr("Oyuna özel ayarlar"), text: qsTr("Klip süresi, çözünürlük, kare hızı ve ses kanalları her oyun için ayrı belirlenebilir.") },
                { title: qsTr("Sürükle ve bırak"), text: qsTr("Klipler doğrudan klasörlere ve diğer uygulamalara bırakılabilir.") },
                { title: qsTr("Oynatma hızı"), text: qsTr("Klipler yavaşlatılarak, hızlandırılarak veya hızlı ileri sarılarak izlenebilir.") },
                { title: qsTr("Özelleştirilebilir kısayollar"), text: qsTr("Oynatıcı, düzenleyici ve uygulama içi kısayollar ayarlardan değiştirilebilir.") },
                { title: qsTr("Sorun bildirme"), text: qsTr("Sürüm, donanım ve günlük bilgilerini içeren bir rapor hazırlanıp gönderilebilir.") }
            ]
        },
        {
            title: qsTr("Değişiklikler"),
            entries: [
                { title: qsTr("Ses kanalı adları"), text: qsTr("Düzenleyicideki ses kanalları, kaydedilen uygulamanın adıyla gösterilir."), hidden: !panel.onWindows },
                { title: qsTr("Zaman çizgisi"), text: qsTr("İleri geri sarma sırasında görüntü daha net ve akıcıdır.") },
                { title: qsTr("İlk kurulum"), text: qsTr("Sistem dili ve donanıma uygun kayıt ayarları otomatik seçilir.") }
            ]
        },
        {
            title: qsTr("Düzeltilen sorunlar"),
            entries: [
                { title: qsTr("HDR ekranlarda siyah veya soluk renkli kaydedilen klipler"), hidden: !panel.onWindows },
                { title: qsTr("Oyun klasörü yerine ana klasöre kaydedilen klipler") },
                { title: qsTr("Oyun olarak algılanan tarayıcı, oynatıcı ve başlatıcılar") },
                { title: qsTr("Uygulama açıkken başarısız olan kurulum"), hidden: !panel.onWindows }
            ]
        },
        {
            title: qsTr("Kaldırılanlar"),
            entries: [{ title: qsTr("Arayüz yoğunluğu ayarı") }]
        }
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
