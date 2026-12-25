pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

// The few choices that matter before the first clip. Everything here is also in the settings.
StagePanel {
    id: panel

    readonly property int micTrack: configManager.audioTracks.findIndex(track => track.role === "mic")

    closePolicy: Popup.NoAutoClose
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
                Layout.fillWidth: true
                text: choice.title
                font.family: Theme.fontSans
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            Text {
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

        Choice {
            title: qsTr("Dil")
            note: qsTr("Arayüz ve bildirimler bu dilde olur.")

            SegmentedControl {
                options: [{ value: "en_US", label: "English" }, { value: "tr_TR", label: "Türkçe" }]
                currentValue: appCore.currentLanguage
                onSelected: function(value) { appCore.setLanguage(value) }
            }
        }

        Choice {
            visible: appCore.backendAvailable
            title: qsTr("Anlık tekrar")
            note: qsTr("Son %1 saniyeyi bellekte hazır tutar.").arg(configManager.replayDurationSec)

            ToggleSwitch {
                checked: appCore.replayArmed
                onToggled: function() { appCore.toggleReplayArm() }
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
            note: configManager.outputDirectory

            StageButton {
                implicitHeight: 36
                text: qsTr("Değiştir")
                onClicked: appCore.browseOutputDirectory()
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
