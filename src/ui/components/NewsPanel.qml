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
            title: qsTr("Düzeltilen sorunlar"),
            entries: [
                { title: qsTr("Kliplerin ayarlanan süreden kısa kaydedilmesi") },
                { title: qsTr("Kaydedilemeyen kliplerin kaydedilmiş gibi bildirilmesi"), hidden: !panel.onWindows },
                { title: qsTr("Silme ve geri yükleme hatalarında uyarı çıkmaması") },
                { title: qsTr("E-posta uygulaması olmayan bilgisayarlarda sorun bildirilememesi") }
            ]
        },
        {
            title: qsTr("Değişiklikler"),
            entries: [
                { title: qsTr("Yeni varsayılan kısayollar"), text: qsTr("NVIDIA ve AMD uygulamalarının tuşlarıyla çakışmaz. Kaydetme Alt+Insert, anlık tekrar Alt+PageUp, video kaydı Alt+PageDown, seçili alan Alt+Shift+S, düzenleyerek yakalama Alt+Shift+E oldu. Değiştirilmiş kısayollar aynı kaldı.") }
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
                textFormat: Text.PlainText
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
                                textFormat: Text.PlainText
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

                                        width: parent ? parent.width : 0
                                        spacing: 1

                                        Text {
                                            textFormat: Text.PlainText
                                            width: parent.width
                                            text: entry.modelData.title
                                            wrapMode: Text.WordWrap
                                            font.family: Theme.fontSans
                                            font.pixelSize: 16
                                            font.weight: Font.DemiBold
                                            color: Theme.ink
                                        }
                                        Text {
                                            textFormat: Text.PlainText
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
