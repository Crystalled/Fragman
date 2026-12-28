pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

Item {
    id: view

    property bool screenshots: false
    property bool viewerOpen: false
    property bool shortcutsActive: true
    property real currentId: 0
    readonly property var library: view.screenshots ? shotModel : clipModel
    readonly property bool compact: view.width < 1000
    readonly property int sideMargin: 28
    readonly property bool trash: view.library.section === "trash"

    signal openRequested(real mediaId)
    signal editRequested(real mediaId)

    readonly property var sections: {
        const list = [
            { value: "all", label: qsTr("Tümü") },
            { value: "favorites", label: qsTr("Favoriler") }
        ]
        if (!view.screenshots)
            list.push({ value: "trimmed", label: qsTr("Kırpılanlar") })
        list.push({ value: "trash", label: qsTr("Çöp kutusu") })
        return list
    }

    readonly property var sortOptions: [
        { value: "date_desc", label: qsTr("En yeni") },
        { value: "date_asc", label: qsTr("En eski") },
        { value: "size_desc", label: qsTr("En büyük") },
        { value: "size_asc", label: qsTr("En küçük") },
        { value: "name_asc", label: qsTr("İsme göre") }
    ]

    function clearSearch() {
        searchDebounce.stop()
        searchInput.text = ""
        view.library.searchQuery = ""
    }

    function clearFilters() {
        view.clearSearch()
        view.library.section = "all"
        view.library.source = "*"
    }

    // Deletes what is selected, or the card the keyboard is on.
    function remove(permanent) {
        const forGood = permanent || view.trash
        const selected = view.library.selectedCount
        const row = view.library.rowOf(view.currentId)
        if (selected === 0 && row < 0)
            return
        const run = function() {
            if (selected > 0) {
                forGood ? view.library.eraseSelected() : view.library.deleteSelected(true)
                return
            }
            const next = view.library.idAt(row + 1) || view.library.idAt(row - 1)
            if (forGood ? view.library.eraseItem(view.currentId) : view.library.deleteItem(view.currentId, true))
                view.currentId = next
        }
        if (forGood || configManager.confirmBeforeDelete)
            confirmPanel.ask(Math.max(1, selected), forGood, run)
        else
            run()
    }

    function emptyTrash() {
        const count = view.library.sectionCounts.trash || 0
        if (count > 0)
            confirmPanel.ask(count, true, function() { view.library.emptyTrash() })
    }

    function openRow(row) {
        const id = view.library.idAt(row)
        if (id > 0 && view.trash) {
            view.library.toggleSelection(id)
        } else if (id > 0) {
            view.currentId = id
            view.openRequested(id)
        }
    }

    function moveTo(row) {
        if (row < 0 || row >= grid.cells.length)
            return
        view.currentId = view.library.idAt(row)
        grid.reveal(row)
    }

    function moveVertically(direction) {
        const from = view.library.rowOf(view.currentId)
        const cell = grid.cells[from]
        if (!cell) {
            view.moveTo(0)
            return
        }
        const center = cell.x + cell.width / 2
        let lineY = -1
        let best = -1
        let bestDistance = 0
        for (let row = from + direction; row >= 0 && row < grid.cells.length; row += direction) {
            const other = grid.cells[row]
            if (other.y === cell.y)
                continue
            if (lineY < 0)
                lineY = other.y
            if (other.y !== lineY)
                break
            const distance = Math.abs(other.x + other.width / 2 - center)
            if (best < 0 || distance < bestDistance) {
                best = row
                bestDistance = distance
            }
        }
        view.moveTo(best)
    }

    focus: true
    Keys.onLeftPressed: view.moveTo(Math.max(0, view.library.rowOf(view.currentId) - 1))
    Keys.onRightPressed: view.moveTo(view.library.rowOf(view.currentId) + 1)
    Keys.onUpPressed: view.moveVertically(-1)
    Keys.onDownPressed: view.moveVertically(1)
    Keys.onReturnPressed: view.openRow(view.library.rowOf(view.currentId))
    Keys.onEnterPressed: view.openRow(view.library.rowOf(view.currentId))

    onViewerOpenChanged: {
        if (view.viewerOpen)
            return
        view.forceActiveFocus()
        grid.reveal(view.library.rowOf(view.currentId))
    }
    Component.onCompleted: {
        if (editorController.hasMedia)
            view.currentId = editorController.mediaId
        view.forceActiveFocus()
        Qt.callLater(function() { grid.reveal(view.library.rowOf(view.currentId)) })
    }
    Component.onDestruction: {
        view.library.clearSelection()
        if (view.trash)
            view.library.section = "all"
    }

    Shortcut {
        sequences: windowKeys.keys.search
        enabled: view.shortcutsActive && !view.viewerOpen
        onActivated: {
            searchInput.forceActiveFocus()
            searchInput.selectAll()
        }
    }
    Shortcut {
        sequences: windowKeys.keys.selectAll
        enabled: view.shortcutsActive && !view.viewerOpen && !searchInput.activeFocus
        onActivated: view.library.selectAll()
    }
    Shortcut {
        sequences: windowKeys.keys.remove
        enabled: view.shortcutsActive && !view.viewerOpen && !searchInput.activeFocus
        onActivated: view.remove(false)
    }
    Shortcut {
        sequences: windowKeys.keys.erase
        enabled: view.shortcutsActive && !view.viewerOpen && !searchInput.activeFocus
        onActivated: view.remove(true)
    }
    Shortcut {
        sequences: ["Escape"]
        enabled: view.shortcutsActive && !view.viewerOpen && view.library.hasSelection
        onActivated: view.library.clearSelection()
    }

    Timer {
        id: searchDebounce
        interval: 150
        onTriggered: view.library.searchQuery = searchInput.text
    }

    Connections {
        target: view.library
        function onFilterChanged() {
            grid.contentY = 0
        }
    }

    Connections {
        target: editorController
        function onMediaChanged() {
            if (view.viewerOpen && editorController.mediaId > 0)
                view.currentId = editorController.mediaId
        }
    }

    component SideEntry: Item {
        id: entry

        property string label: ""
        property int count: 0
        property bool active: false
        property bool large: false
        readonly property bool visualFocus: entry.activeFocus

        signal chosen()
        signal menuRequested()

        width: parent ? parent.width : 0
        height: entry.large ? 40 : 30
        activeFocusOnTab: true
        Keys.onReturnPressed: entry.chosen()
        Keys.onSpacePressed: entry.chosen()

        Text {
            id: entryText
            textFormat: Text.PlainText
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, parent.width - countText.implicitWidth - 10)
            text: entry.label
            font: entry.large
                ? appCore.titleFont(26, !entry.active)
                : Qt.font({ family: Theme.fontSans, pixelSize: 15, weight: entry.active ? Font.DemiBold : Font.Medium })
            color: entry.active || entryMouse.containsMouse ? Theme.ink : Theme.mute
            elide: Text.ElideRight
        }

        Rectangle {
            visible: entry.active && entry.large
            y: entryText.y + entryText.height + 2
            width: Math.min(44, entryText.width)
            height: 3
            color: Theme.primary
        }

        Text {
            id: countText
            textFormat: Text.PlainText
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: entry.count
            font.family: Theme.fontSans
            font.pixelSize: 14
            color: entry.active ? Theme.primary : Theme.faint
        }

        MouseArea {
            id: entryMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: function(mouse) {
                if (mouse.button === Qt.RightButton)
                    entry.menuRequested()
                else
                    entry.chosen()
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.canvas
    }

    ColumnLayout {
        id: side
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.leftMargin: view.sideMargin
        anchors.topMargin: 14
        anchors.bottomMargin: 20
        width: view.compact ? 150 : 190
        enabled: !view.viewerOpen
        spacing: 0

        Repeater {
            model: view.sections

            SideEntry {
                id: sectionEntry
                required property var modelData
                objectName: "librarySection_" + modelData.value
                Layout.fillWidth: true
                Layout.preferredHeight: height
                large: true
                label: modelData.label
                count: view.library.sectionCounts[modelData.value] || 0
                active: view.library.section === modelData.value
                onChosen: view.library.section = modelData.value
                onMenuRequested: {
                    if (modelData.value === "trash" && count > 0)
                        trashMenu.open()
                }

                Popup {
                    id: trashMenu
                    objectName: "trashMenu"
                    y: sectionEntry.height + 2
                    width: sectionEntry.width
                    padding: 4
                    background: Rectangle {
                        radius: 5
                        color: Theme.surfaceCard
                        border.width: 1
                        border.color: Theme.hairlineStrong
                    }

                    contentItem: StageButton {
                        objectName: "trashMenuEmpty"
                        implicitHeight: 38
                        glyph: "trash"
                        text: qsTr("Çöp kutusunu boşalt")
                        onClicked: {
                            trashMenu.close()
                            view.emptyTrash()
                        }
                    }
                }
            }
        }

        Item {
            id: sourceHeader

            readonly property bool shown: configManager.librarySourcesShown
            readonly property bool visualFocus: sourceHeader.activeFocus

            function toggle() { configManager.librarySourcesShown = !sourceHeader.shown }

            objectName: "librarySourcesToggle"
            visible: sourceList.visible
            Layout.topMargin: 16
            Layout.fillWidth: true
            implicitHeight: 28
            activeFocusOnTab: true
            Keys.onReturnPressed: sourceHeader.toggle()
            Keys.onSpacePressed: sourceHeader.toggle()

            Text {
                textFormat: Text.PlainText
                anchors.verticalCenter: parent.verticalCenter
                text: view.screenshots ? qsTr("Uygulamalar") : qsTr("Oyunlar")
                font.family: Theme.fontSans
                font.pixelSize: 13
                color: sourceMouse.containsMouse ? Theme.ink : Theme.mute
            }
            GlyphIcon {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 12
                height: 12
                name: sourceHeader.shown ? "up" : "down"
                tint: sourceMouse.containsMouse ? Theme.ink : Theme.mute
            }
            MouseArea {
                id: sourceMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: sourceHeader.toggle()
            }
        }

        ListView {
            id: sourceList
            visible: view.library.sources.some(source => source.name.length > 0)
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            // The one that filters the page stays in sight.
            model: sourceHeader.shown ? view.library.sources : view.library.sources.filter(source => source.name === view.library.source)

            delegate: SideEntry {
                required property var modelData
                width: sourceList.width
                label: modelData.name.length > 0 ? modelData.name : qsTr("Diğer")
                count: modelData.count
                active: view.library.source === modelData.name
                onChosen: view.library.source = active ? "*" : modelData.name
            }
        }

        Item {
            visible: !sourceList.visible
            Layout.fillHeight: true
        }

        Text {
            textFormat: Text.PlainText
            Layout.topMargin: 14
            text: view.library.formattedScopeSize
            font: appCore.titleFont(26)
            color: Theme.ink
        }
        Text {
            textFormat: Text.PlainText
            text: {
                if (view.trash)
                    return qsTr("çöp kutusunda")
                const count = view.library.sectionCounts.all || 0
                if (count === 1)
                    return view.screenshots ? qsTr("1 görüntü diskte") : qsTr("1 klip diskte")
                return (view.screenshots ? qsTr("%1 görüntü diskte") : qsTr("%1 klip diskte")).arg(count)
            }
            font.family: Theme.fontSans
            font.pixelSize: 13
            color: Theme.faint
        }
    }

    RowLayout {
        id: toolbar
        anchors.left: side.right
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: 28
        anchors.rightMargin: view.sideMargin
        anchors.topMargin: 10
        height: 38
        enabled: !view.viewerOpen
        spacing: 8

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredWidth: 320
            Layout.maximumWidth: 320
            Layout.fillHeight: true
            radius: Theme.pillRadius
            color: Theme.surfaceElevated
            border.width: searchInput.activeFocus ? 1 : 0
            border.color: Theme.primary

            GlyphIcon {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                name: "search"
                tint: Theme.mute
            }

            TextField {
                id: searchInput
                objectName: "librarySearch"
                anchors.fill: parent
                anchors.leftMargin: 32
                anchors.rightMargin: 8
                placeholderText: view.screenshots ? qsTr("Uygulama veya tarih ara") : qsTr("Oyun veya tarih ara")
                placeholderTextColor: Theme.faint
                color: Theme.ink
                font.family: Theme.fontSans
                font.pixelSize: 15
                font.weight: Font.Medium
                verticalAlignment: TextInput.AlignVCenter
                background: Item {}
                text: view.library.searchQuery
                Keys.onShortcutOverride: function(event) { event.accepted = event.key === Qt.Key_Escape }
                Keys.onEscapePressed: {
                    view.clearSearch()
                    view.forceActiveFocus()
                }
                Keys.onDownPressed: {
                    view.forceActiveFocus()
                    view.moveTo(0)
                }
                onTextEdited: searchDebounce.restart()
                onAccepted: {
                    searchDebounce.stop()
                    view.library.searchQuery = text
                    view.forceActiveFocus()
                }
            }
        }

        Item {
            Layout.fillWidth: true
        }

        DarkComboBox {
            Layout.preferredWidth: 130
            Layout.fillHeight: true
            boldDisplay: true
            model: view.sortOptions
            textRole: "label"
            valueRole: "value"
            currentIndex: Math.max(0, view.sortOptions.findIndex(option => option.value === view.library.sortOrder))
            onActivated: function(idx) {
                view.library.sortOrder = view.sortOptions[idx].value
            }
        }

        SegmentedControl {
            objectName: "libraryCardSize"
            options: [{ value: 0, label: "S" }, { value: 1, label: "M" }, { value: 2, label: "L" }]
            horizontalPad: 24
            currentValue: configManager.libraryCardSize
            onSelected: function(value) { appCore.setLibraryCardSize(value) }
        }
    }

    RowLayout {
        id: trashBar
        anchors.left: toolbar.left
        anchors.right: toolbar.right
        anchors.top: toolbar.bottom
        anchors.topMargin: visible ? 12 : 0
        height: visible ? 38 : 0
        visible: view.trash && (view.library.sectionCounts.trash || 0) > 0
        enabled: !view.viewerOpen
        spacing: 16

        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: qsTr("Silinenler %1 gün saklanır, ardından kalıcı olarak kaldırılır.").arg(view.library.trashDays)
            font.family: Theme.fontSans
            font.pixelSize: 15
            color: Theme.mute
            wrapMode: Text.WordWrap
            maximumLineCount: 2
        }

        StageButton {
            objectName: "emptyTrash"
            implicitHeight: 38
            text: qsTr("Çöp kutusunu boşalt")
            onClicked: view.emptyTrash()
        }
    }

    // Only the cards on screen exist; each one is reused for the row that scrolls into its place.
    Flickable {
        id: grid

        readonly property int gap: 10
        readonly property int captionHeight: 58
        readonly property real innerWidth: Math.max(100, grid.width - 14)
        readonly property int cardSize: configManager.libraryCardSize
        readonly property var cells: {
            const revision = view.library.layoutRevision
            return view.screenshots
                ? grid.arrangeWhole(view.library.aspectRatios(), grid.innerWidth, [100, 150, 220][grid.cardSize])
                : grid.arrangeEven(view.library.count, grid.innerWidth, [190, 270, 370][grid.cardSize])
        }
        readonly property int firstRow: grid.rowAtOrAfter(grid.contentY - 4)
        readonly property int neededCards: Math.max(0, grid.rowAtOrAfter(grid.contentY + grid.height, true) - grid.firstRow)
        property int pool: 0

        function arrangeEven(count, width, wanted) {
            const columns = Math.max(2, Math.round((width + grid.gap) / (wanted + grid.gap)))
            const cardWidth = Math.floor((width - (columns - 1) * grid.gap) / columns)
            const imageHeight = Math.round(cardWidth * 9 / 16)
            const result = []
            for (let i = 0; i < count; ++i) {
                result.push({
                    x: (i % columns) * (cardWidth + grid.gap),
                    y: Math.floor(i / columns) * (imageHeight + grid.captionHeight),
                    width: cardWidth,
                    height: imageHeight
                })
            }
            return result
        }

        // Fills every line edge to edge while keeping the shape of each picture.
        function arrangeWhole(ratios, width, wanted) {
            const result = []
            let line = []
            let lineWidth = 0
            let y = 0
            const flush = function(last) {
                const free = width - (line.length - 1) * grid.gap
                const scale = last ? Math.min(1, free / lineWidth) : free / lineWidth
                const imageHeight = Math.round(wanted * Math.min(scale, 1.25))
                let x = 0
                for (const cardWidth of line) {
                    result.push({ x: Math.round(x), y: y, width: Math.floor(cardWidth * scale), height: imageHeight })
                    x += cardWidth * scale + grid.gap
                }
                y += imageHeight + grid.captionHeight
                line = []
                lineWidth = 0
            }
            for (const ratio of ratios) {
                const cardWidth = wanted * Math.max(0.9, Math.min(2.6, ratio))
                if (line.length > 0 && lineWidth + cardWidth + line.length * grid.gap > width)
                    flush(false)
                line.push(cardWidth)
                lineWidth += cardWidth
            }
            if (line.length > 0)
                flush(true)
            return result
        }

        function rowAtOrAfter(y, byTop) {
            let low = 0
            let high = grid.cells.length
            while (low < high) {
                const middle = (low + high) >> 1
                const cell = grid.cells[middle]
                if (cell.y + (byTop ? 0 : cell.height + grid.captionHeight) <= y)
                    low = middle + 1
                else
                    high = middle
            }
            return low
        }

        function reveal(row) {
            const cell = grid.cells[row]
            if (!cell)
                return
            const bottom = cell.y + cell.height + grid.captionHeight
            if (cell.y < grid.contentY)
                grid.contentY = Math.max(0, cell.y - 4)
            else if (bottom > grid.contentY + grid.height)
                grid.contentY = bottom - grid.height
        }

        function fitPool() {
            if (grid.neededCards > grid.pool)
                grid.pool = Math.ceil(grid.neededCards / 8) * 8 + 8
        }

        objectName: "libraryGrid"
        anchors.left: side.right
        anchors.right: parent.right
        anchors.top: trashBar.bottom
        anchors.bottom: parent.bottom
        anchors.leftMargin: 24
        anchors.rightMargin: view.sideMargin - 10
        anchors.topMargin: 8
        enabled: !view.viewerOpen
        clip: true
        contentWidth: width
        contentHeight: {
            const last = grid.cells[grid.cells.length - 1]
            return last ? last.y + last.height + grid.captionHeight + (view.library.hasSelection ? 90 : 12) : 0
        }
        boundsBehavior: Flickable.StopAtBounds
        maximumFlickVelocity: 4500
        flickDeceleration: 3200
        onNeededCardsChanged: grid.fitPool()
        onCardSizeChanged: {
            grid.pool = 0
            Qt.callLater(function() {
                grid.fitPool()
                grid.reveal(view.library.rowOf(view.currentId))
            })
        }
        Component.onCompleted: grid.fitPool()

        ScrollBar.vertical: DarkScrollBar {}

        SmoothWheelHandler {
            flickable: grid
            pixelsPerNotch: 170
        }

        Repeater {
            model: grid.pool

            MediaCard {
                id: card

                required property int index
                readonly property int row: grid.firstRow + ((card.index - grid.firstRow) % grid.pool + grid.pool) % grid.pool
                readonly property var cell: grid.cells[card.row]

                visible: card.cell !== undefined && card.mediaId > 0
                x: card.cell ? card.cell.x + 4 : 0
                y: card.cell ? card.cell.y + 4 : 0
                width: card.cell ? card.cell.width : 0
                height: imageHeight + 44
                imageHeight: card.cell ? card.cell.height : 0
                whole: view.screenshots
                current: view.currentId === card.mediaId
                selecting: view.library.hasSelection
                item: {
                    const revision = view.library.revision
                    return card.cell ? view.library.itemAt(card.row) : {}
                }

                onOpened: view.openRow(card.row)
                onSelectionToggled: view.library.toggleSelection(card.mediaId)
                onFavoriteToggled: libraryModel.toggleFavorite(card.mediaId)
                onCopyRequested: clipMedia.copyMedia(card.mediaId)
                onDragStarted: clipMedia.dragOut(view.library.dragIds(card.mediaId))
                onDeleteRequested: view.library.deleteItem(card.mediaId, true)
                onRestoreRequested: view.library.restoreItem(card.mediaId)
                onMenuRequested: {
                    cardMenu.trashed = card.trashed
                    cardMenu.mediaId = card.mediaId
                    cardMenu.filePath = card.item.filePath
                    cardMenu.mediaType = card.item.mediaType
                    cardMenu.favorite = card.favorite
                    cardMenu.popup()
                }
            }
        }
    }

    Column {
        id: emptyNote

        readonly property bool nothingYet: ((view.trash ? view.library.sectionCounts.trash : view.library.sectionCounts.all) || 0) === 0

        anchors.centerIn: grid
        visible: view.library.count === 0
        spacing: 14

        Text {
            textFormat: Text.PlainText
            anchors.horizontalCenter: parent.horizontalCenter
            text: {
                if (!emptyNote.nothingYet)
                    return qsTr("Eşleşen bir şey yok")
                if (view.trash)
                    return qsTr("Çöp kutusu boş")
                return view.screenshots ? qsTr("Henüz ekran görüntüsü yok") : qsTr("Henüz klip yok")
            }
            font: appCore.titleFont(44)
            color: Theme.ink
        }

        Text {
            textFormat: Text.PlainText
            visible: emptyNote.nothingYet
            anchors.horizontalCenter: parent.horizontalCenter
            text: view.trash
                ? qsTr("Silinenler %1 gün burada saklanır.").arg(view.library.trashDays)
                : view.screenshots
                ? qsTr("Aldığın ekran görüntüleri burada durur.")
                : appCore.saveReplayShortcut.length > 0
                    ? qsTr("Oyundayken %1 tuşlarına bas, son %2 saniye buraya gelir.")
                        .arg(appCore.saveReplayShortcut).arg(configManager.currentReplaySec)
                    : qsTr("Klip kaydetmek için ayarlardan bir kısayol seç.")
            font.family: Theme.fontSans
            font.pixelSize: 16
            color: Theme.mute
        }

        StageButton {
            visible: !emptyNote.nothingYet
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Filtreleri temizle")
            onClicked: view.clearFilters()
        }
    }

    Rectangle {
        visible: view.library.hasSelection && !view.viewerOpen
        anchors.horizontalCenter: grid.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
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
                textFormat: Text.PlainText
                Layout.leftMargin: 6
                Layout.rightMargin: 10
                text: qsTr("%1 öğe seçildi").arg(view.library.selectedCount)
                font.family: Theme.fontSans
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: Theme.ink
            }

            StageButton {
                implicitHeight: 38
                visible: view.trash
                objectName: "restoreSelected"
                primary: true
                text: qsTr("Geri yükle")
                onClicked: view.library.restoreSelected()
            }

            StageButton {
                implicitHeight: 38
                visible: !view.screenshots && !view.trash && view.library.selectedCount > 1
                objectName: "mergeButton"
                primary: true
                text: qsTr("Birleştir")
                onClicked: mergePanel.show(view.library.selectedItems())
            }

            StageButton {
                implicitHeight: 38
                visible: !view.screenshots && !view.trash
                objectName: "gameButton"
                text: qsTr("Oyunu değiştir")
                onClicked: gamePanel.show(view.library.selectedItems().map(clip => clip.mediaId))
            }

            StageButton {
                implicitHeight: 38
                text: qsTr("Tümünü seç")
                onClicked: view.library.selectAll()
            }

            StageButton {
                implicitHeight: 38
                text: qsTr("Seçimi temizle")
                onClicked: view.library.clearSelection()
            }

            StageButton {
                implicitHeight: 38
                text: view.trash ? qsTr("Kalıcı olarak sil") : qsTr("Seçilenleri sil")
                onClicked: view.remove(false)
            }
        }
    }

    ConfirmPanel {
        id: confirmPanel
    }

    MergePanel {
        id: mergePanel
        objectName: "mergePanel"
        onAccepted: function(ids) {
            if (exportQueue.enqueueMerge(ids) > 0)
                view.library.clearSelection()
        }
    }

    GamePanel {
        id: gamePanel
        objectName: "gamePanel"
        games: view.library.sources.map(source => source.name).filter(name => name.length > 0)
        onAccepted: function(ids, game) {
            view.library.setGame(ids, game)
            view.library.clearSelection()
        }
    }

    StageMenu {
        id: cardMenu
        selectable: true
        onEditRequested: view.editRequested(cardMenu.mediaId)
        onGameRequested: gamePanel.show([cardMenu.mediaId])
        onSelectRequested: view.library.toggleSelection(cardMenu.mediaId)
        onDeleteRequested: view.library.deleteItem(cardMenu.mediaId, true)
        onRestoreRequested: view.library.restoreItem(cardMenu.mediaId)
        onEraseRequested: {
            const id = cardMenu.mediaId
            confirmPanel.ask(1, true, function() { view.library.eraseItem(id) })
        }
    }
}
