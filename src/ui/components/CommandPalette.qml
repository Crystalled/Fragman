pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

Item {
    id: palette

    property int cardRadius: 8
    property int controlRadius: 8
    property int selectedIndex: 0
    property point lastPointer: Qt.point(-1, -1)

    signal navigateTab(int tabIndex)
    signal openSettings(string category)

    readonly property var allCommands: {
        if (!palette.visible)
            return []
        var list = [
            { id: "tab_home", label: qsTr("Ana sayfa"), hint: qsTr("Kayıt durumu ve son klipler"), shortcut: windowKeys.labels.home },
            { id: "tab_clips", label: qsTr("Klipler"), hint: qsTr("Bütün klipler bir arada"), shortcut: windowKeys.labels.clips },
            { id: "tab_shots", label: qsTr("Görüntüler"), hint: qsTr("Ekran görüntüleri"), shortcut: windowKeys.labels.screenshots },
            { id: "tab_settings", label: qsTr("Ayarlar"), hint: qsTr("Dil, görünüm, depolama ve kısayollar"), shortcut: windowKeys.labels.settings },
            { id: "set_video", label: qsTr("Görüntü ayarları"), hint: qsTr("Çözünürlük, kare hızı ve codec"), shortcut: "" },
            { id: "set_audio", label: qsTr("Ses ayarları"), hint: qsTr("Oyun, sohbet ve mikrofon kanalları"), shortcut: "" },
            { id: "ss_region", label: qsTr("Seçili Alanı Yakala"), hint: qsTr("Ekranda seçtiğiniz alanı kaydeder"), shortcut: "" },
            { id: "ss_full", label: qsTr("Tam Ekranı Yakala"), hint: qsTr("Tüm ekranı kaydeder ve panoya kopyalar"), shortcut: "" },
            { id: "ss_edit", label: qsTr("Düzenleyerek Yakala"), hint: qsTr("Kaydetmeden önce ekran görüntüsünün üzerine çizim yapılır"), shortcut: "" }
        ]

        if (appCore.backendAvailable) {
            list.push({
                id: "toggle_replay",
                label: appCore.replayArmed ? qsTr("Anlık Tekrarı Kapat") : qsTr("Anlık Tekrarı Aç"),
                hint: qsTr("Arka plan RAM tamponunu açıp kapatır"),
                shortcut: ""
            })
            list.push({
                id: "toggle_record",
                label: appCore.recordingActive ? qsTr("Kaydı Durdur") : qsTr("Kaydı Başlat"),
                hint: qsTr("Video kaydını başlatır veya durdurur"),
                shortcut: ""
            })
        }

        list.push(
            { id: "filter_favorites", label: qsTr("Favori klipler"), hint: qsTr("Yıldızlı klipleri listele"), shortcut: "" },
            { id: "trash", label: qsTr("Çöp kutusu"), hint: qsTr("Silinen klipleri listele"), shortcut: "" },
            { id: "rescan", label: qsTr("Kütüphaneyi Yenile"), hint: qsTr("Kayıt klasörünü yeniden tara"), shortcut: "" },
            { id: "open_out", label: qsTr("Kayıt Klasörünü Aç"), hint: configManager.outputDirectoryText, shortcut: "" },
            { id: "tray_teardown", label: qsTr("Tepsiye Küçült"), hint: qsTr("Pencereyi kapatıp arka planda düşük bellekle çalışır"), shortcut: "" }
        )
        return list
    }

    function searchKey(text) {
        return String(text).toLowerCase().replace(/\u0307/g, "").replace(/\u0131/g, "i")
    }

    readonly property var filteredCommands: {
        var q = palette.searchKey(searchField.text.trim())
        var src = palette.allCommands
        var out = []
        var i = 0
        var item = null
        if (q.length === 0)
            return src
        for (i = 0; i < src.length; ++i) {
            item = src[i]
            if (palette.searchKey(item.label).indexOf(q) !== -1 ||
                palette.searchKey(item.hint).indexOf(q) !== -1) {
                out.push(item)
            }
        }
        return out
    }

    function open() {
        searchField.text = ""
        palette.selectedIndex = 0
        palette.lastPointer = Qt.point(-1, -1)
        palette.visible = true
        searchField.forceActiveFocus()
    }

    function close() {
        palette.visible = false
    }

    function moveSelection(step) {
        var count = palette.filteredCommands.length
        if (count === 0)
            return
        palette.selectedIndex = (palette.selectedIndex + step + count) % count
        cmdWheel.stopAnimation()
        cmdList.positionViewAtIndex(palette.selectedIndex, ListView.Contain)
    }

    function runCommand(cmdId) {
        palette.close()
        if (cmdId === "tab_home") {
            palette.navigateTab(4)
        } else if (cmdId === "tab_clips") {
            palette.navigateTab(0)
        } else if (cmdId === "tab_shots") {
            palette.navigateTab(1)
        } else if (cmdId === "tab_settings") {
            palette.navigateTab(2)
        } else if (cmdId === "set_video") {
            palette.openSettings("video")
        } else if (cmdId === "set_audio") {
            palette.openSettings("audio")
        } else if (cmdId === "ss_region") {
            appCore.captureRegionScreenshot()
        } else if (cmdId === "ss_full") {
            appCore.captureFullscreenScreenshot()
        } else if (cmdId === "ss_edit") {
            appCore.editScreenshot()
        } else if (cmdId === "toggle_replay") {
            appCore.toggleReplayArm()
        } else if (cmdId === "toggle_record") {
            appCore.toggleRecording()
        } else if (cmdId === "filter_favorites") {
            clipModel.searchQuery = ""
            clipModel.source = "*"
            clipModel.section = "favorites"
            palette.navigateTab(0)
        } else if (cmdId === "trash") {
            clipModel.searchQuery = ""
            clipModel.source = "*"
            clipModel.section = "trash"
            palette.navigateTab(0)
        } else if (cmdId === "rescan") {
            appCore.rescanLibrary()
        } else if (cmdId === "open_out") {
            appCore.openOutputDirectory()
        } else if (cmdId === "tray_teardown") {
            appCore.requestUiTeardown()
        }
    }

    anchors.fill: parent
    visible: false
    z: 100

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, 0.72)

        MouseArea {
            anchors.fill: parent
            onClicked: palette.close()
            onWheel: function(wheel) { wheel.accepted = true }
        }
    }

    Rectangle {
        id: dialogBox
        anchors.horizontalCenter: parent.horizontalCenter
        y: Math.min(72, Math.max(24, parent.height * 0.11))
        width: Math.min(parent.width - 48, 580)
        height: Math.min(parent.height - 96, 460)
        radius: palette.cardRadius
        color: Theme.surfaceCard
        border.width: Theme.borderWidth
        border.color: Theme.hairline
        clip: true

        MouseArea {
            anchors.fill: parent
            onClicked: {}
            onWheel: function(wheel) { wheel.accepted = true }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            Item {
                Layout.fillWidth: true
                implicitHeight: 64

                Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    anchors.topMargin: 12
                    anchors.bottomMargin: 12
                    radius: Theme.pillRadius
                    color: Theme.surfaceHover
                    border.width: Theme.borderWidth
                    border.color: searchField.activeFocus ? Theme.primary : Theme.hairline

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        spacing: 10

                        Item {
                            Layout.preferredWidth: 15
                            Layout.preferredHeight: 15

                            Rectangle {
                                x: 1
                                y: 1
                                width: 10
                                height: 10
                                radius: 5
                                color: "transparent"
                                border.width: 1.6
                                border.color: searchField.activeFocus ? Theme.primary : Theme.mute
                            }
                            Rectangle {
                                x: 9.5
                                y: 11
                                width: 5.5
                                height: 1.6
                                radius: 0.8
                                rotation: 45
                                antialiasing: true
                                color: searchField.activeFocus ? Theme.primary : Theme.mute
                            }
                        }

                        TextField {
                            id: searchField
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            placeholderText: qsTr("Komut ara veya sayfaya git...")
                            placeholderTextColor: Theme.mute
                            color: Theme.ink
                            font.family: Theme.fontSans
                            font.pixelSize: 14
                            verticalAlignment: TextInput.AlignVCenter
                            background: Item {}

                            onTextChanged: palette.selectedIndex = 0

                            Keys.onPressed: function(event) {
                                var count = palette.filteredCommands.length
                                var idx = 0
                                if (event.key === Qt.Key_Escape) {
                                    event.accepted = true
                                    palette.close()
                                } else if (event.key === Qt.Key_Down || event.key === Qt.Key_Tab) {
                                    event.accepted = true
                                    palette.moveSelection(1)
                                } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Backtab) {
                                    event.accepted = true
                                    palette.moveSelection(-1)
                                } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && count > 0) {
                                    event.accepted = true
                                    idx = Math.min(palette.selectedIndex, count - 1)
                                    palette.runCommand(palette.filteredCommands[idx].id)
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: Theme.borderWidth
                    color: Theme.hairline
                }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                ListView {
                    id: cmdList
                    anchors.fill: parent
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    pixelAligned: true
                    visible: palette.filteredCommands.length > 0
                    model: palette.filteredCommands
                    topMargin: 8
                    bottomMargin: 8
                    spacing: 4
                    ScrollBar.vertical: DarkScrollBar {}

                    SmoothWheelHandler {
                        id: cmdWheel
                        flickable: cmdList
                        pixelsPerNotch: 110
                    }

                    delegate: Item {
                        id: cmdDelegate

                        required property var modelData
                        required property int index
                        readonly property bool isCurrent: cmdDelegate.index === palette.selectedIndex

                        width: cmdList.width
                        height: 48

                        Rectangle {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            radius: palette.controlRadius
                            color: cmdDelegate.isCurrent
                                ? Theme.surfaceRaised
                                : (cmdMouse.containsMouse ? Theme.surfaceElevated : "transparent")

                            Rectangle {
                                anchors.left: parent.left
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                anchors.topMargin: 8
                                anchors.bottomMargin: 8
                                width: 3
                                radius: 2
                                visible: cmdDelegate.isCurrent
                                color: Theme.primary
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 14
                                anchors.rightMargin: 14
                                spacing: 12

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2

                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: cmdDelegate.modelData.label
                                        font.family: Theme.fontSans
                                        font.pixelSize: 13
                                        font.weight: cmdDelegate.isCurrent ? Font.Bold : Font.Medium
                                        color: Theme.ink
                                        elide: Text.ElideRight
                                    }

                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: cmdDelegate.modelData.hint
                                        font.family: Theme.fontSans
                                        font.pixelSize: 11
                                        color: Theme.mute
                                        elide: Text.ElideRight
                                    }
                                }

                                Rectangle {
                                    visible: cmdDelegate.modelData.shortcut.length > 0
                                    implicitHeight: 22
                                    implicitWidth: scText.implicitWidth + 14
                                    radius: Theme.pillRadius
                                    color: Theme.surfaceElevated

                                    Text {
                                        id: scText
                                        textFormat: Text.PlainText
                                        anchors.centerIn: parent
                                        text: cmdDelegate.modelData.shortcut
                                        font: appCore.monoFont(11)
                                        color: Theme.ink
                                    }
                                }
                            }

                            MouseArea {
                                id: cmdMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onPositionChanged: function(mouse) {
                                    var pos = cmdMouse.mapToItem(palette, mouse.x, mouse.y)
                                    if (palette.lastPointer.x >= 0 && (pos.x !== palette.lastPointer.x || pos.y !== palette.lastPointer.y))
                                        palette.selectedIndex = cmdDelegate.index
                                    palette.lastPointer = Qt.point(pos.x, pos.y)
                                }
                                onClicked: palette.runCommand(cmdDelegate.modelData.id)
                            }
                        }
                    }
                }

                Text {
                    anchors.centerIn: parent
                    visible: palette.filteredCommands.length === 0
                    text: qsTr("Eşleşen komut bulunamadı")
                    font.family: Theme.fontSans
                    font.pixelSize: 13
                    color: Theme.mute
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 34
                Layout.margins: 1
                Layout.topMargin: 0
                color: Theme.surface
                radius: palette.cardRadius - 1

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: parent.radius
                    color: Theme.surface
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: Theme.borderWidth
                    color: Theme.hairline
                }

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.leftMargin: 16
                    text: qsTr("↑↓ Gezin  ·  Enter Çalıştır  ·  Esc Kapat")
                    font.family: Theme.fontSans
                    font.pixelSize: 11
                    color: Theme.faint
                }
            }
        }
    }
}
