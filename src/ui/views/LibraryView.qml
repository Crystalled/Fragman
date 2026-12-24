pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ClipStudio.UI

Item {
    id: view

    property bool confirmBulkDelete: false
    property real focusId: 0
    readonly property int sideMargin: 28

    signal openMediaRequested(real mediaId, bool play)
    signal editRequested(real mediaId)

    readonly property var chips: {
        const list = [{ type: "video", game: "", label: qsTr("Hepsi") }]
        const games = libraryModel.videoGames
        for (let i = 0; i < games.length; ++i)
            list.push({ type: "video", game: games[i], label: games[i] })
        list.push({ type: "favorite_videos", game: "", label: qsTr("Favoriler") })
        list.push({ type: "trimmed", game: "", label: qsTr("Kırpılanlar") })
        return list
    }

    readonly property var sortOptions: [
        { value: "date_desc", label: qsTr("En yeni") },
        { value: "date_asc", label: qsTr("En eski") },
        { value: "size_desc", label: qsTr("En büyük") },
        { value: "name_asc", label: qsTr("Ada göre") }
    ]

    function clearSearch() {
        searchDebounce.stop()
        searchInput.text = ""
        libraryModel.searchQuery = ""
    }

    function showBackdrop(mediaId, thumbnailUrl) {
        view.focusId = mediaId
        backdropTimer.pending = clipMedia.backdropUrl(thumbnailUrl)
        backdropTimer.restart()
    }

    Component.onCompleted: {
        const known = view.chips.some(function(chip) {
            return chip.type === libraryModel.typeFilter && chip.game === libraryModel.gameFilter
        })
        if (!known) {
            libraryModel.gameFilter = ""
            libraryModel.typeFilter = "video"
        }
        const start = Math.max(0, libraryModel.rowOf(editorController.mediaId))
        view.focusId = libraryModel.idAt(start)
        backdrop.source = clipMedia.backdropUrl(libraryModel.thumbnailAt(start))
        if (start > 0)
            Qt.callLater(function() { grid.positionViewAtIndex(start, GridView.Center) })
    }

    Component.onDestruction: libraryModel.clearSelection()

    Shortcut {
        sequences: [StandardKey.Find]
        onActivated: {
            searchInput.forceActiveFocus()
            searchInput.selectAll()
        }
    }

    Shortcut {
        sequences: ["Escape"]
        enabled: libraryModel.hasSelection
        onActivated: libraryModel.clearSelection()
    }

    Timer {
        id: searchDebounce
        interval: 150
        onTriggered: libraryModel.searchQuery = searchInput.text
    }

    Timer {
        id: bulkDeleteReset
        interval: 3000
        onTriggered: view.confirmBulkDelete = false
    }

    Timer {
        id: backdropTimer
        property string pending: ""
        interval: 140
        onTriggered: if (backdropTimer.pending.length > 0) backdrop.source = backdropTimer.pending
    }

    Connections {
        target: libraryModel
        function onFilterChanged() {
            if (!searchDebounce.running && searchInput.text !== libraryModel.searchQuery)
                searchInput.text = libraryModel.searchQuery
        }
        function onSelectionChanged() {
            view.confirmBulkDelete = false
            bulkDeleteReset.stop()
        }
    }

    Image {
        id: backdrop
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: Math.min(parent.height, width * 9 / 16)
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        retainWhileLoading: true
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.rgba(0.027, 0.027, 0.031, 0.50) }
            GradientStop { position: 0.26; color: Qt.rgba(0.027, 0.027, 0.031, 0.79) }
            GradientStop { position: 0.58; color: Theme.canvas }
        }
    }

    ColumnLayout {
        id: header
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: view.sideMargin
        anchors.rightMargin: view.sideMargin
        anchors.topMargin: 30
        spacing: 20

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Text {
                Layout.fillWidth: true
                text: qsTr("Tüm klipler")
                font: appCore.titleFont(view.width < 1120 ? 50 : 72)
                lineHeight: 0.9
                color: Theme.ink
                elide: Text.ElideRight
            }

            DarkComboBox {
                Layout.alignment: Qt.AlignBottom
                Layout.bottomMargin: 6
                implicitWidth: 130
                implicitHeight: 42
                boldDisplay: true
                model: view.sortOptions
                textRole: "label"
                valueRole: "value"
                currentIndex: Math.max(0, view.sortOptions.findIndex(function(option) {
                    return option.value === libraryModel.sortOrder
                }))
                onActivated: function(idx) {
                    libraryModel.sortOrder = view.sortOptions[idx].value
                }
            }

            Rectangle {
                Layout.alignment: Qt.AlignBottom
                Layout.bottomMargin: 6
                Layout.preferredWidth: view.width < 1000 ? 230 : 320
                Layout.preferredHeight: 42
                radius: Theme.pillRadius
                color: Qt.rgba(1, 1, 1, 0.12)
                border.width: searchInput.activeFocus ? 1 : 0
                border.color: Theme.primary

                GlyphIcon {
                    anchors.left: parent.left
                    anchors.leftMargin: 14
                    anchors.verticalCenter: parent.verticalCenter
                    name: "search"
                    tint: Theme.mute
                }

                TextField {
                    id: searchInput
                    anchors.fill: parent
                    anchors.leftMargin: 34
                    anchors.rightMargin: 10
                    placeholderText: qsTr("Oyun veya tarih ara")
                    placeholderTextColor: Theme.mute
                    color: Theme.ink
                    font.family: Theme.fontSans
                    font.pixelSize: 15
                    font.weight: Font.Medium
                    verticalAlignment: TextInput.AlignVCenter
                    background: Item {}
                    text: libraryModel.searchQuery
                    Keys.onShortcutOverride: function(event) { event.accepted = event.key === Qt.Key_Escape }
                    Keys.onEscapePressed: {
                        view.clearSearch()
                        searchInput.focus = false
                    }
                    onTextEdited: searchDebounce.restart()
                    onAccepted: {
                        searchDebounce.stop()
                        libraryModel.searchQuery = text
                    }
                }
            }
        }

        ListView {
            id: chipList
            Layout.fillWidth: true
            Layout.preferredHeight: 36
            orientation: ListView.Horizontal
            spacing: 8
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            model: view.chips

            delegate: Rectangle {
                id: chip

                required property var modelData
                readonly property bool active: libraryModel.typeFilter === chip.modelData.type
                    && libraryModel.gameFilter === chip.modelData.game
                readonly property bool visualFocus: chip.activeFocus

                function choose() {
                    libraryModel.gameFilter = chip.modelData.game
                    libraryModel.typeFilter = chip.modelData.type
                }

                width: chipText.implicitWidth + 30
                height: 36
                radius: Theme.pillRadius
                color: chip.active ? Theme.primary : (chipMouse.containsMouse ? Theme.glassHover : Theme.chip)
                activeFocusOnTab: true
                Keys.onReturnPressed: chip.choose()
                Keys.onSpacePressed: chip.choose()

                Text {
                    id: chipText
                    anchors.centerIn: parent
                    text: chip.modelData.label
                    font.family: Theme.fontSans
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    color: chip.active ? Theme.textOnPrimary : Theme.ink
                }

                MouseArea {
                    id: chipMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: chip.choose()
                }
            }
        }
    }

    GridView {
        id: grid

        readonly property int gap: 12
        readonly property int labelHeight: 38
        readonly property int columns: Math.max(1, width < 960 ? 2 : (width < 1720 ? 3 : 4))
        readonly property int imageHeight: Math.round((cellWidth - gap) * 9 / 16)

        objectName: "clipGrid"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.leftMargin: view.sideMargin - 4
        anchors.rightMargin: view.sideMargin - gap - 4
        anchors.topMargin: 10
        leftMargin: 4
        bottomMargin: 24
        clip: true
        cellWidth: Math.floor((width - 4) / columns)
        cellHeight: imageHeight + labelHeight
        boundsBehavior: Flickable.StopAtBounds
        pixelAligned: true
        maximumFlickVelocity: 4500
        flickDeceleration: 3200
        cacheBuffer: 0
        reuseItems: true
        model: libraryModel

        ScrollBar.vertical: DarkScrollBar {}

        SmoothWheelHandler {
            flickable: grid
            pixelsPerNotch: 150
        }

        delegate: Item {
            id: cell

            required property real mediaId
            required property string filePath
            required property string mediaType
            required property string thumbnailUrl
            required property string formattedDuration
            required property string dayLabel
            required property string title
            required property string subtitle
            required property bool favorite
            required property bool selected
            readonly property bool hovered: cellHover.hovered
            readonly property bool focused: view.focusId === cell.mediaId

            width: grid.cellWidth
            height: grid.cellHeight

            Text {
                width: frame.width
                height: 28
                text: cell.dayLabel
                font: appCore.titleFont(21)
                color: Theme.ink
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }

            Rectangle {
                id: frame
                y: 32
                width: grid.cellWidth - grid.gap
                height: grid.imageHeight
                color: Theme.surfaceElevated

                HoverHandler {
                    id: cellHover
                    onHoveredChanged: if (hovered) view.showBackdrop(cell.mediaId, cell.thumbnailUrl)
                }

                Image {
                    anchors.fill: parent
                    source: cell.thumbnailUrl
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 64
                    gradient: Gradient {
                        GradientStop { position: 0.0; color: "transparent" }
                        GradientStop { position: 1.0; color: Qt.rgba(0, 0, 0, 0.62) }
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -3
                    visible: cell.focused || cell.selected
                    radius: 5
                    color: "transparent"
                    border.width: 2
                    border.color: Theme.primary
                }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: Qt.PointingHandCursor
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.RightButton) {
                            cellMenu.mediaId = cell.mediaId
                            cellMenu.filePath = cell.filePath
                            cellMenu.mediaType = cell.mediaType
                            cellMenu.favorite = cell.favorite
                            cellMenu.popup()
                        } else if (libraryModel.hasSelection || (mouse.modifiers & Qt.ControlModifier)) {
                            libraryModel.toggleSelection(cell.mediaId)
                        } else {
                            view.openMediaRequested(cell.mediaId, false)
                        }
                    }
                }

                Text {
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.rightMargin: 12
                    anchors.bottomMargin: 10
                    text: cell.formattedDuration
                    font: appCore.titleFont(18)
                    color: Theme.ink
                }

                Text {
                    visible: !cell.hovered && cell.title.length > 0 && cell.subtitle.length > 0
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.leftMargin: 12
                    anchors.bottomMargin: 10
                    width: parent.width - 90
                    text: cell.title
                    font.family: Theme.fontSans
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    color: Theme.ink
                    elide: Text.ElideRight
                }

                GlyphIcon {
                    visible: cell.favorite
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 12
                    name: "starFilled"
                    tint: Theme.primary
                }

                Rectangle {
                    visible: cell.selected
                    x: 12
                    y: 12
                    width: 26
                    height: 26
                    radius: 4
                    color: Theme.primary

                    GlyphIcon {
                        anchors.centerIn: parent
                        name: "check"
                        tint: Theme.textOnPrimary
                    }
                }

                Loader {
                    active: cell.hovered && !libraryModel.hasSelection
                    x: 12
                    y: parent.height - 52

                    sourceComponent: Row {
                        spacing: 6

                        StageButton {
                            implicitHeight: 40
                            primary: true
                            glyph: "play"
                            tip: qsTr("Oynat")
                            onClicked: view.openMediaRequested(cell.mediaId, true)
                        }
                        StageButton {
                            implicitHeight: 40
                            solid: true
                            glyph: "copy"
                            tip: qsTr("Klibi kopyala")
                            onClicked: clipMedia.copyMedia(cell.mediaId)
                        }
                        StageButton {
                            implicitHeight: 40
                            solid: true
                            glyph: cell.favorite ? "starFilled" : "star"
                            tip: cell.favorite ? qsTr("Favorilerden çıkar") : qsTr("Favorilere ekle")
                            onClicked: cell.mediaId === editorController.mediaId
                                ? editorController.toggleFavorite()
                                : libraryModel.toggleFavorite(cell.mediaId)
                        }
                    }
                }
            }
        }
    }

    Column {
        anchors.centerIn: parent
        visible: libraryModel.count === 0
        spacing: 14

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: clipModel.count === 0 ? qsTr("Henüz klip yok") : qsTr("Eşleşen klip yok")
            font: appCore.titleFont(44)
            color: Theme.ink
        }

        StageButton {
            visible: clipModel.count > 0
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Filtreleri temizle")
            onClicked: {
                view.clearSearch()
                libraryModel.gameFilter = ""
                libraryModel.typeFilter = "video"
            }
        }
    }

    Rectangle {
        visible: libraryModel.hasSelection
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        width: selectionRow.implicitWidth + 28
        height: 58
        radius: 6
        color: Theme.surfaceCard
        border.width: 1
        border.color: Theme.hairlineStrong

        MouseArea {
            anchors.fill: parent
        }

        RowLayout {
            id: selectionRow
            anchors.centerIn: parent
            spacing: 8

            Text {
                Layout.leftMargin: 6
                Layout.rightMargin: 10
                text: qsTr("%1 öğe seçildi").arg(libraryModel.selectedCount)
                font.family: Theme.fontSans
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: Theme.ink
            }

            StageButton {
                implicitHeight: 38
                text: qsTr("Tümünü seç")
                onClicked: libraryModel.selectAll()
            }

            StageButton {
                implicitHeight: 38
                text: qsTr("Seçimi temizle")
                onClicked: libraryModel.clearSelection()
            }

            StageButton {
                implicitHeight: 38
                primary: view.confirmBulkDelete
                text: view.confirmBulkDelete
                    ? qsTr("Onayla (%1)").arg(libraryModel.selectedCount)
                    : qsTr("Seçilenleri sil")
                onClicked: {
                    if (configManager.confirmBeforeDelete && !view.confirmBulkDelete) {
                        view.confirmBulkDelete = true
                        bulkDeleteReset.restart()
                        return
                    }
                    view.confirmBulkDelete = false
                    bulkDeleteReset.stop()
                    if (libraryModel.isSelected(editorController.mediaId))
                        editorController.closeMedia()
                    libraryModel.deleteSelected(true)
                }
            }
        }
    }

    StageMenu {
        id: cellMenu
        selectable: true
        onEditRequested: view.editRequested(cellMenu.mediaId)
        onSelectRequested: libraryModel.toggleSelection(cellMenu.mediaId)
        onDeleteRequested: {
            if (cellMenu.mediaId === editorController.mediaId)
                editorController.closeMedia()
            libraryModel.deleteItem(cellMenu.mediaId, true)
        }
    }
}
