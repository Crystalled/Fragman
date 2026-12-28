pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

// The few choices that matter before the first clip. Everything here is also in the settings.
StagePanel {
    id: panel

    readonly property int micTrack: configManager.audioTracks.findIndex(track => track.role === "mic")

    readonly property var replayNotes: ({
        manual: qsTr("Ana sayfadan açınca son %1 saniyeyi bellekte tutar."),
        auto_game: qsTr("Oyun açılınca son %1 saniyeyi bellekte tutmaya başlar."),
        always: qsTr("Son %1 saniyeyi her zaman bellekte tutar.")
    })

    closePolicy: Popup.NoAutoClose
    height: Math.min(implicitHeight, parent ? parent.height - 40 : implicitHeight)
    width: Math.min(620, parent ? parent.width - 48 : 620)

    component Choice: RowLayout {
        id: choice

        default property alias control: slot.data
        property string title: ""
        property string note: ""

        Layout.fillWidth: true
        Layout.minimumHeight: 48
        spacing: 18

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 1

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: choice.title
                font.family: Theme.fontSans
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: choice.note
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                font.family: Theme.fontSans
                font.pixelSize: 14
                color: Theme.mute
            }
        }

        RowLayout {
            id: slot
        }
    }

    contentItem: ColumnLayout {
        spacing: 14

        Text {
            text: qsTr("Fragman’a hoş geldin")
            font: appCore.titleFont(30)
            color: Theme.ink
        }

        Flickable {
            id: area
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: choices.implicitHeight
            contentHeight: choices.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: DarkScrollBar {}

            ColumnLayout {
                id: choices
                width: parent.width - (area.contentHeight > area.height + 1 ? 14 : 0)
                spacing: 14

                Choice {
                    title: qsTr("Dil")
                    note: qsTr("Arayüz ve bildirimler bu dilde olur.")

                    SegmentedControl {
                        options: [{ value: "en_US", label: qsTr("İngilizce") }, { value: "tr_TR", label: qsTr("Türkçe") }]
                        currentValue: appCore.currentLanguage
                        onSelected: function(value) { appCore.setLanguage(value) }
                    }
                }

                Choice {
                    visible: appCore.backendAvailable
                    title: qsTr("Anlık tekrar")
                    note: panel.replayNotes[configManager.replayMode].arg(configManager.replayDurationSec)

                    SegmentedControl {
                        options: [
                            { value: "manual", label: qsTr("Manuel") },
                            { value: "auto_game", label: qsTr("Oyun Açıkken") },
                            { value: "always", label: qsTr("Sürekli") }
                        ]
                        currentValue: configManager.replayMode
                        onSelected: function(value) { appCore.setReplayMode(value) }
                    }
                }

                Choice {
                    title: qsTr("Klibi kaydet")
                    note: qsTr("Oyundayken bu tuşa bas, son anlar klip olur.")

                    KeyBox {
                        action: 0
                        sequence: appCore.saveReplayShortcut
                    }
                }

                Choice {
                    visible: panel.micTrack >= 0
                    title: qsTr("Mikrofon")
                    note: qsTr("Sesin kliplere ayrı bir kanal olarak eklenir.")

                    ToggleSwitch {
                        checked: panel.micTrack >= 0 && configManager.audioTracks[panel.micTrack].enabled
                        onToggled: function(value) { appCore.setAudioTrackEnabled(panel.micTrack, value) }
                    }
                }

                Choice {
                    title: qsTr("Kayıt klasörü")
                    note: configManager.outputDirectoryText

                    StageButton {
                        implicitHeight: 36
                        text: qsTr("Değiştir")
                        onClicked: appCore.browseOutputDirectory()
                    }
                }

                Choice {
                    title: qsTr("Açılışta başlat")
                    note: qsTr("Bilgisayar açılınca arka planda hazır olur.")

                    ToggleSwitch {
                        checked: configManager.startWithSystem
                        onToggled: function(value) { appCore.setStartWithSystem(value) }
                    }
                }

                Choice {
                    title: qsTr("Arka planda başlat")
                    note: qsTr("Kendin açtığında da pencere yerine simge olarak başlar.")

                    ToggleSwitch {
                        checked: configManager.startMinimizedToTray
                        onToggled: function(value) { appCore.setStartMinimizedToTray(value) }
                    }
                }
            }
        }

        StageButton {
            Layout.alignment: Qt.AlignRight
            Layout.topMargin: 6
            primary: true
            text: qsTr("Başla")
            onClicked: appCore.finishIntro()
        }
    }
}
