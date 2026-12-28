pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import Fragman.UI

Menu {
    id: menu

    property real mediaId: 0
    property string filePath: ""
    property string mediaType: ""
    property bool favorite: false
    property bool selectable: false
    property bool confirming: false
    property bool trashed: false
    property bool marked: false
    readonly property bool isVideo: menu.mediaType !== "screenshot"

    signal editRequested()
    signal renameRequested()
    signal gameRequested()
    signal selectRequested()
    signal deleteRequested()
    signal restoreRequested()
    signal eraseRequested()
    signal clearBookmarksRequested()

    component Entry: MenuItem {
        id: entry

        property bool danger: false

        implicitWidth: 250
        implicitHeight: entry.visible ? 36 : 0
        height: implicitHeight
        leftPadding: 14
        rightPadding: 14

        contentItem: Text {
            textFormat: Text.PlainText
            text: entry.text
            font.family: Theme.fontSans
            font.pixelSize: 14
            font.weight: Font.Medium
            color: !entry.enabled ? Theme.faint : (entry.danger ? Theme.statusDanger : Theme.ink)
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            radius: 3
            color: entry.highlighted ? Theme.surfaceRaised : "transparent"
        }
    }

    component Line: MenuSeparator {
        topPadding: 4
        bottomPadding: 4
        contentItem: Rectangle {
            implicitHeight: 1
            color: Theme.hairline
        }
    }

    padding: 5
    margins: 8

    background: Rectangle {
        implicitWidth: 260
        radius: 5
        color: Theme.surfaceCard
        border.width: 1
        border.color: Theme.hairlineStrong
    }

    onAboutToShow: menu.confirming = false

    Entry {
        visible: menu.trashed
        text: qsTr("Geri yükle")
        onTriggered: menu.restoreRequested()
    }
    Entry {
        visible: !menu.trashed
        text: menu.isVideo ? qsTr("Ayrıntılı düzenleyici") : qsTr("Düzenleyicide aç")
        onTriggered: menu.editRequested()
    }
    Entry {
        visible: !menu.selectable && !menu.trashed
        text: qsTr("Başlığı değiştir")
        onTriggered: menu.renameRequested()
    }
    Entry {
        visible: !menu.trashed
        text: menu.favorite ? qsTr("Favorilerden çıkar") : qsTr("Favorilere ekle")
        onTriggered: menu.mediaId === editorController.mediaId
            ? editorController.toggleFavorite()
            : libraryModel.toggleFavorite(menu.mediaId)
    }
    Entry {
        visible: menu.selectable && menu.isVideo && !menu.trashed
        text: qsTr("Oyunu değiştir")
        onTriggered: menu.gameRequested()
    }
    Entry {
        visible: menu.selectable
        text: qsTr("Seç")
        onTriggered: menu.selectRequested()
    }
    Line {
        visible: !menu.trashed
        height: visible ? implicitHeight : 0
    }
    Entry {
        visible: menu.marked
        text: qsTr("Yer imlerini temizle")
        onTriggered: menu.clearBookmarksRequested()
    }
    Entry {
        visible: !menu.trashed
        text: qsTr("Dosya adını kopyala")
        onTriggered: clipMedia.copyText(menu.filePath.slice(menu.filePath.lastIndexOf("/") + 1))
    }
    Entry {
        visible: !menu.trashed
        text: qsTr("Klasörde göster")
        onTriggered: libraryModel.revealInFolder(menu.filePath)
    }
    Line {}
    Entry {
        danger: true
        text: menu.confirming ? qsTr("Silmeyi onayla") : menu.trashed ? qsTr("Kalıcı olarak sil") : qsTr("Sil")
        onTriggered: {
            if ((menu.trashed || configManager.confirmBeforeDelete) && !menu.confirming) {
                Qt.callLater(function() {
                    menu.open()
                    menu.confirming = true
                })
                return
            }
            menu.deleteRequested()
        }
    }
    Entry {
        visible: !menu.trashed
        danger: true
        text: qsTr("Kalıcı olarak sil")
        onTriggered: menu.eraseRequested()
    }
}
