pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ClipStudio.UI

Item {
    id: view

    property int cardRadius: 8
    property int controlRadius: 8
    property int contentPadding: 24
    property bool confirmBulkDelete: false

    signal openMediaRequested(real mediaId)

    function clearSearch() {
        searchDebounceTimer.stop()
        searchInput.text = ""
        libraryModel.searchQuery = ""
    }

    Shortcut {
        sequences: [StandardKey.Find]
        onActivated: {
            searchInput.forceActiveFocus()
            searchInput.selectAll()
        }
    }

    Connections {
        target: libraryModel
        function onFilterChanged() {
            if (!searchDebounceTimer.running && searchInput.text !== libraryModel.searchQuery)
                searchInput.text = libraryModel.searchQuery
        }
        function onSelectionChanged() {
            view.confirmBulkDelete = false
            bulkDeleteResetTimer.stop()
        }
    }

    Timer {
        id: bulkDeleteResetTimer
        interval: 3000
        repeat: false
        onTriggered: view.confirmBulkDelete = false
    }

    Timer {
        id: searchDebounceTimer
        interval: 150
        repeat: false
        onTriggered: libraryModel.searchQuery = searchInput.text
    }

    readonly property var typeFilterOptions: [
        { value: "all", label: qsTr("Tümü") },
        { value: "video", label: qsTr("Videolar") },
        { value: "screenshot", label: qsTr("Ekran Görüntüleri") },
        { value: "favorites", label: qsTr("Favoriler") }
    ]

    readonly property var sortOptions: [
        { value: "date_desc", label: qsTr("En Yeni") },
        { value: "date_asc", label: qsTr("En Eski") },
        { value: "size_desc", label: qsTr("En Büyük") },
        { value: "name_asc", label: qsTr("Ada Göre") }
    ]

    readonly property var gameChipModel: {
        var list = [""]
        var games = libraryModel.availableGames
        var i = 0
        for (i = 0; i < games.length; ++i) {
            list.push(games[i])
        }
        return list
    }

    component PillBtn: Button {
        id: pbBtn

        property color accentColor: Theme.ink
        property color bgFill: Theme.surfaceElevated

        implicitHeight: 34
        leftPadding: 14
        rightPadding: 14

        HoverHandler {
            cursorShape: pbBtn.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        contentItem: Text {
            text: pbBtn.text
            font.family: Theme.fontSans
            font.pixelSize: 12
            font.weight: Font.Bold
            color: pbBtn.enabled ? pbBtn.accentColor : Theme.faint
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            radius: Theme.pillRadius
            color: pbBtn.down
                ? Theme.surfacePressed
                : (pbBtn.hovered ? Theme.surfaceRaised : pbBtn.bgFill)

            Behavior on color {
                ColorAnimation { duration: Theme.animFast }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: headerCol.implicitHeight + 28

            ColumnLayout {
                id: headerCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: view.contentPadding
                anchors.rightMargin: view.contentPadding
                anchors.topMargin: 20
                spacing: 14

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    Text {
                        text: qsTr("Kütüphane")
                        font: appCore.displayFont(28, -0.3)
                        color: Theme.ink
                    }

                    Item {
                        Layout.fillWidth: true
                    }

                    Text {
                        text: qsTr("%1 öğe · %2").arg(libraryModel.totalCount).arg(libraryModel.formattedTotalSize)
                        font.family: Theme.fontSans
                        font.pixelSize: 12
                        font.weight: Font.Medium
                        color: Theme.mute
                    }

                    PillBtn {
                        text: qsTr("Yenile")
                        onClicked: appCore.rescanLibrary()
                    }

                    DarkComboBox {
                        id: sortCombo
                        implicitWidth: 138
                        popupRadius: view.cardRadius
                        boldDisplay: true
                        model: view.sortOptions
                        textRole: "label"
                        valueRole: "value"
                        currentIndex: {
                            var i = 0
                            for (i = 0; i < view.sortOptions.length; ++i) {
                                if (view.sortOptions[i].value === libraryModel.sortOrder)
                                    return i
                            }
                            return 0
                        }
                        onActivated: function(idx) {
                            libraryModel.sortOrder = view.sortOptions[idx].value
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 160
                        Layout.maximumWidth: 320
                        Layout.preferredHeight: 36
                        radius: Theme.pillRadius
                        color: Theme.surfaceHover
                        border.width: searchInput.activeFocus ? Theme.borderWidth : 0
                        border.color: searchInput.activeFocus ? Theme.primary : "transparent"

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 10
                            spacing: 8

                            Item {
                                Layout.preferredWidth: 14
                                Layout.preferredHeight: 14

                                Rectangle {
                                    x: 1
                                    y: 1
                                    width: 9
                                    height: 9
                                    radius: 4.5
                                    color: "transparent"
                                    border.width: 1.5
                                    border.color: searchInput.activeFocus ? Theme.primary : Theme.mute
                                }
                                Rectangle {
                                    x: 8.5
                                    y: 10
                                    width: 5
                                    height: 1.5
                                    radius: 0.75
                                    rotation: 45
                                    antialiasing: true
                                    color: searchInput.activeFocus ? Theme.primary : Theme.mute
                                }
                            }

                            TextField {
                                id: searchInput
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                placeholderText: qsTr("Oyun veya dosya ara...")
                                placeholderTextColor: Theme.mute
                                color: Theme.ink
                                font.family: Theme.fontSans
                                font.pixelSize: 13
                                verticalAlignment: TextInput.AlignVCenter
                                background: Item {}
                                text: libraryModel.searchQuery
                                Keys.onEscapePressed: {
                                    view.clearSearch()
                                    searchInput.focus = false
                                }
                                onTextEdited: searchDebounceTimer.restart()
                                onAccepted: {
                                    searchDebounceTimer.stop()
                                    libraryModel.searchQuery = text
                                }
                            }

                            MouseArea {
                                Layout.preferredWidth: 22
                                Layout.preferredHeight: 22
                                visible: searchInput.text.length > 0
                                cursorShape: Qt.PointingHandCursor
                                onClicked: view.clearSearch()

                                Text {
                                    anchors.centerIn: parent
                                    text: "×"
                                    font.family: Theme.fontSans
                                    font.pixelSize: 15
                                    font.weight: Font.Bold
                                    color: Theme.mute
                                }
                            }
                        }
                    }

                    SegmentedControl {
                        controlRadius: view.controlRadius
                        horizontalPad: 18
                        options: view.typeFilterOptions
                        currentValue: libraryModel.typeFilter
                        onSelected: function(val) {
                            libraryModel.typeFilter = val
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                    }
                }
            }
        }

        Item {
            visible: libraryModel.availableGames.length >= 2
            Layout.fillWidth: true
            Layout.preferredHeight: 44

            Flickable {
                id: chipFlick
                anchors.fill: parent
                anchors.leftMargin: view.contentPadding
                anchors.rightMargin: view.contentPadding
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.HorizontalFlick
                contentWidth: chipRow.implicitWidth
                contentHeight: height

                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: function(event) {
                        var delta = event.angleDelta.x !== 0 ? event.angleDelta.x : event.angleDelta.y
                        chipFlick.contentX = Math.max(0, Math.min(chipFlick.contentX - delta * 0.6,
                                                                  Math.max(0, chipFlick.contentWidth - chipFlick.width)))
                    }
                }

                RowLayout {
                    id: chipRow
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 8

                    Repeater {
                        model: view.gameChipModel

                        delegate: Rectangle {
                            id: gameChip

                            required property string modelData
                            readonly property bool active: libraryModel.gameFilter === gameChip.modelData

                            implicitHeight: 30
                            implicitWidth: chipText.width + 24
                            radius: Theme.pillRadius
                            color: gameChip.active
                                ? Theme.ink
                                : (chipMouse.containsMouse ? Theme.surfaceRaised : Theme.surfaceHover)

                            Text {
                                id: chipText
                                anchors.centerIn: parent
                                width: Math.min(implicitWidth, 200)
                                elide: Text.ElideRight
                                text: gameChip.modelData.length === 0 ? qsTr("Tüm Oyunlar") : gameChip.modelData
                                font.family: Theme.fontSans
                                font.pixelSize: 12
                                font.weight: gameChip.active ? Font.Bold : Font.Medium
                                color: gameChip.active ? Theme.textOnPrimary : Theme.ink
                            }

                            MouseArea {
                                id: chipMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: libraryModel.gameFilter = gameChip.modelData
                            }
                        }
                    }
                }
            }
        }

        Rectangle {
            visible: libraryModel.hasSelection
            Layout.fillWidth: true
            Layout.preferredHeight: 46
            color: Theme.surfaceCard

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: view.contentPadding
                anchors.rightMargin: view.contentPadding
                spacing: 10

                Text {
                    text: qsTr("%1 öğe seçildi").arg(libraryModel.selectedCount)
                    font.family: Theme.fontSans
                    font.pixelSize: 13
                    font.weight: Font.Bold
                    color: Theme.ink
                }

                Item {
                    Layout.fillWidth: true
                }

                PillBtn {
                    text: qsTr("Tümünü Seç")
                    onClicked: libraryModel.selectAll()
                }

                PillBtn {
                    text: qsTr("Seçimi Temizle")
                    onClicked: libraryModel.clearSelection()
                }

                PillBtn {
                    text: view.confirmBulkDelete
                        ? qsTr("Onayla (%1)").arg(libraryModel.selectedCount)
                        : qsTr("Seçilenleri Sil")
                    bgFill: Theme.statusErrorBg
                    accentColor: Theme.ink
                    onClicked: {
                        if (configManager.confirmBeforeDelete && !view.confirmBulkDelete) {
                            view.confirmBulkDelete = true
                            bulkDeleteResetTimer.restart()
                            return
                        }
                        view.confirmBulkDelete = false
                        bulkDeleteResetTimer.stop()
                        libraryModel.deleteSelected(true)
                    }
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            GridView {
                id: mediaGrid
                anchors.fill: parent
                anchors.leftMargin: view.contentPadding
                anchors.rightMargin: view.contentPadding - cardSpacing
                anchors.topMargin: 12
                anchors.bottomMargin: 16
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                pixelAligned: true
                maximumFlickVelocity: 4500
                flickDeceleration: 3200
                cacheBuffer: 120
                reuseItems: true
                visible: libraryModel.count > 0

                readonly property int minCardWidth: 236
                readonly property int cardSpacing: 16
                readonly property int cols: Math.max(1, Math.floor(width / (minCardWidth + cardSpacing)))

                cellWidth: Math.floor(width / cols)
                cellHeight: Math.floor((cellWidth - cardSpacing) * 9 / 16) + 80 + cardSpacing

                model: libraryModel

                ScrollBar.vertical: DarkScrollBar {}

                SmoothWheelHandler {
                    flickable: mediaGrid
                    pixelsPerNotch: 155
                }

                delegate: Item {
                    id: cellDelegate

                    required property real mediaId
                    required property string filePath
                    required property string fileName
                    required property string mediaType
                    required property string gameName
                    required property string thumbnailUrl
                    required property string formattedDate
                    required property string formattedDuration
                    required property string formattedSize
                    required property string resolutionText
                    required property bool favorite
                    required property bool selected

                    width: mediaGrid.cellWidth
                    height: mediaGrid.cellHeight
                    GridView.onPooled: mediaCard.confirmDelete = false

                    MediaCard {
                        id: mediaCard
                        anchors.fill: parent
                        anchors.rightMargin: mediaGrid.cardSpacing
                        anchors.bottomMargin: mediaGrid.cardSpacing
                        mediaId: cellDelegate.mediaId
                        filePath: cellDelegate.filePath
                        fileName: cellDelegate.fileName
                        mediaType: cellDelegate.mediaType
                        gameName: cellDelegate.gameName
                        thumbnailUrl: cellDelegate.thumbnailUrl
                        formattedDate: cellDelegate.formattedDate
                        formattedDuration: cellDelegate.formattedDuration
                        formattedSize: cellDelegate.formattedSize
                        resolutionText: cellDelegate.resolutionText
                        favorite: cellDelegate.favorite
                        selected: cellDelegate.selected
                        cardRadius: view.cardRadius
                        controlRadius: view.controlRadius

                        onOpenRequested: view.openMediaRequested(cellDelegate.mediaId)
                        onToggleFavoriteRequested: libraryModel.toggleFavorite(cellDelegate.mediaId)
                        onToggleSelectionRequested: libraryModel.toggleSelection(cellDelegate.mediaId)
                        onCopyRequested: libraryModel.copyFileToClipboard(cellDelegate.filePath, cellDelegate.mediaType)
                        onRevealRequested: libraryModel.revealInFolder(cellDelegate.filePath)
                        onDeleteRequested: libraryModel.deleteItem(cellDelegate.mediaId, true)
                    }
                }
            }

            Rectangle {
                anchors.centerIn: parent
                visible: libraryModel.count === 0
                width: Math.min(parent.width - 48, 460)
                implicitHeight: emptyCol.implicitHeight + 52
                radius: view.cardRadius
                color: Theme.surfaceCard

                ColumnLayout {
                    id: emptyCol
                    anchors.centerIn: parent
                    width: parent.width - 52
                    spacing: 10

                    Text {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: libraryModel.totalCount === 0
                            ? qsTr("Kütüphane henüz boş")
                            : qsTr("Eşleşen kayıt bulunamadı")
                        font.family: Theme.fontSans
                        font.pixelSize: 16
                        font.weight: Font.Bold
                        color: Theme.ink
                    }

                    Text {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: libraryModel.totalCount === 0
                            ? qsTr("Ana Sayfa veya Yakalama ve Ses sekmesinden ilk klibinizi ya da ekran görüntünüzü oluşturabilirsiniz.")
                            : qsTr("Tüm öğeleri görmek için aramayı veya aktif filtreleri temizleyin.")
                        font.family: Theme.fontSans
                        font.pixelSize: 13
                        color: Theme.mute
                    }

                    PillBtn {
                        visible: libraryModel.totalCount > 0
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Filtreleri Temizle")
                        onClicked: {
                            view.clearSearch()
                            libraryModel.typeFilter = "all"
                            libraryModel.gameFilter = ""
                        }
                    }
                }
            }
        }
    }
}
