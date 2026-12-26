pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

// What the last version brought. Opens once after an update, see kNewsEdition in AppCoreWindow.cpp.
StagePanel {
    id: panel

    readonly property bool onWindows: Qt.platform.os === "windows"
    readonly property var news: [
        {
            title: qsTr("Yeni özellikler"),
            entries: [
                { title: qsTr("Klip birleştirme"), text: qsTr("Seçilen klipler istenen sırayla tek bir videoda birleştirilebilir.") },
                { title: qsTr("Düzenleyerek yakalama"), text: qsTr("Ekran görüntüsünün üzerine kaydetmeden veya kopyalamadan önce çizim yapılabilir.") },
                { title: qsTr("Çöp kutusu"), text: qsTr("Silinen klipler ve görüntüler 30 gün saklanır, bu süre içinde geri yüklenebilir.") },
                { title: qsTr("Uzun klip kaydı"), text: qsTr("Ayrı bir kısayol, ayarlanan sürenin iki katı uzunluğunda klip kaydeder.") },
                { title: qsTr("Oyuna özel ayarlar"), text: qsTr("Klip süresi, görüntü, ses düzeyleri ve kayıt konumu her oyun için ayrı belirlenebilir.") },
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
                { title: qsTr("Zaman çizgisi"), text: qsTr("Sarma sırasında görüntü daha nettir. Shift ile sürüklemek yakındaki kırpma ucunu, Ctrl ile sürüklemek seçimin tamamını taşır.") },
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

    width: Math.min(780, parent ? parent.width - 48 : 780)
    height: Math.min(implicitHeight, parent ? parent.height - 60 : 700)

    contentItem: ColumnLayout {
        spacing: 16

        RowLayout {
            spacing: 12

            Text {
                text: qsTr("Yenilikler")
                font: appCore.titleFont(34)
                color: Theme.ink
            }
            Text {
                text: updater.currentVersion
                font: appCore.titleFont(34, true)
                color: Theme.dim
            }
        }

        Flickable {
            id: area
            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitHeight: list.implicitHeight
            contentHeight: list.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: DarkScrollBar {}

            Column {
                id: list
                width: parent.width - (area.contentHeight > area.height + 1 ? 18 : 0)
                spacing: 18

                Repeater {
                    model: panel.news

                    delegate: Column {
                        id: group

                        required property var modelData
                        required property int index

                        width: list.width
                        spacing: 18

                        Rectangle {
                            visible: group.index > 0
                            width: parent.width
                            height: 1
                            color: Theme.hairline
                        }

                        Row {
                            width: parent.width
                            spacing: 20

                            Text {
                                width: 176
                                text: group.modelData.title
                                wrapMode: Text.WordWrap
                                font: appCore.titleFont(22)
                                color: Theme.primary
                            }

                            Column {
                                topPadding: 4
                                width: parent.width - 196
                                spacing: 10

                                Repeater {
                                    model: group.modelData.entries.filter(entry => !entry.hidden)

                                    delegate: Column {
                                        id: entry

                                        required property var modelData

                                        width: parent.width
                                        spacing: 1

                                        Text {
                                            width: parent.width
                                            text: entry.modelData.title
                                            wrapMode: Text.WordWrap
                                            font.family: Theme.fontSans
                                            font.pixelSize: 16
                                            font.weight: Font.DemiBold
                                            color: Theme.ink
                                        }
                                        Text {
                                            visible: text.length > 0
                                            width: parent.width
                                            text: entry.modelData.text || ""
                                            wrapMode: Text.WordWrap
                                            font.family: Theme.fontSans
                                            font.pixelSize: 14
                                            color: Theme.mute
                                        }
                                    }
                                }
                            }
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
