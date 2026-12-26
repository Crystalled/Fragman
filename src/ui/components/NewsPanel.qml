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
            title: qsTr("Değişiklikler"),
            entries: [
                { title: qsTr("Yeni varsayılan kısayollar"), text: qsTr("NVIDIA ve AMD uygulamalarının tuşlarıyla çakışmaz. Kaydetme Alt+Insert, anlık tekrar Alt+PageUp, video kaydı Alt+PageDown, seçili alan Alt+Shift+S, düzenleyerek yakalama Alt+Shift+E oldu. Değiştirilmiş kısayollar aynı kaldı.") },
                { title: qsTr("İşlemciyle kayıt"), text: qsTr("Daha az bellek, az çekirdekli bilgisayarlarda daha az işlemci gücü kullanır.") }
            ]
        },
        {
            title: qsTr("Yeni özellikler"),
            entries: [
                { title: qsTr("Ana sayfadan silme"), text: qsTr("Klipler ana sayfadan da silinebilir.") },
                { title: qsTr("Varsayılana dönme"), text: qsTr("Kısayollar tek tek veya grup olarak varsayılana döndürülebilir.") },
                { title: qsTr("Sürücü uyarısı"), text: qsTr("NVIDIA sürücüsü kayıt için çok eskiyse ayarlarda belirtilir.") }
            ]
        },
        {
            title: qsTr("Düzeltilen sorunlar"),
            entries: [
                { title: qsTr("Yavaş bilgisayarlarda çok kısa veya boş kaydedilen klipler"), hidden: !panel.onWindows },
                { title: qsTr("Değiştirilen kısayolların görünmemesi veya çalışmaması"), hidden: panel.onWindows },
                { title: qsTr("Seçili alan yerine tüm ekranın yakalanması"), hidden: panel.onWindows },
                { title: qsTr("Ölçekli ekranların olduğundan büyük kaydedilmesi"), hidden: panel.onWindows },
                { title: qsTr("Başarısız kayıt ve ekran görüntülerinde bildirim çıkmaması") }
            ]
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
