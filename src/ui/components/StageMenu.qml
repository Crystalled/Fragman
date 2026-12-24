pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import ClipStudio.UI

Menu {
    id: menu

    property real mediaId: 0
    property string filePath: ""
    property string mediaType: ""
    property bool favorite: false
    property bool selectable: false
    property bool confirming: false
    readonly property bool isVideo: menu.mediaType !== "screenshot"

    signal editRequested()
    signal renameRequested()
    signal sizedCopyRequested(int megabytes)
    signal selectRequested()
    signal deleteRequested()

    component Entry: MenuItem {
        id: entry

        property bool danger: false

        implicitWidth: 250
        implicitHeight: entry.visible ? 36 : 0
        height: implicitHeight
        leftPadding: 14
        rightPadding: 14

        contentItem: Text {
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
        text: menu.isVideo ? qsTr("Ayrıntılı düzenleyici") : qsTr("Düzenleyicide aç")
        onTriggered: menu.editRequested()
    }
    Entry {
        visible: !menu.selectable
        text: qsTr("Başlığı değiştir")
        onTriggered: menu.renameRequested()
    }
    Entry {
        text: menu.favorite ? qsTr("Favorilerden çıkar") : qsTr("Favorilere ekle")
        onTriggered: menu.mediaId === editorController.mediaId
            ? editorController.toggleFavorite()
            : libraryModel.toggleFavorite(menu.mediaId)
    }
    Entry {
        visible: menu.selectable
        text: qsTr("Seç")
        onTriggered: menu.selectRequested()
    }
    Line {}
    Entry {
        visible: menu.isVideo && !menu.selectable
        enabled: !clipMedia.copying
        text: qsTr("%1 MB altında kopyala").arg(50)
        onTriggered: menu.sizedCopyRequested(50)
    }
    Entry {
        visible: menu.isVideo && !menu.selectable
        enabled: !clipMedia.copying
        text: qsTr("%1 MB altında kopyala").arg(20)
        onTriggered: menu.sizedCopyRequested(20)
    }
    Entry {
        visible: menu.isVideo && !menu.selectable
        enabled: !clipMedia.copying
        text: qsTr("%1 MB altında kopyala").arg(10)
        onTriggered: menu.sizedCopyRequested(10)
    }
    Entry {
        text: qsTr("Dosya adını kopyala")
        onTriggered: clipMedia.copyText(menu.filePath.slice(menu.filePath.lastIndexOf("/") + 1))
    }
    Entry {
        text: qsTr("Klasörde göster")
        onTriggered: libraryModel.revealInFolder(menu.filePath)
    }
    Line {}
    Entry {
        danger: true
        text: menu.confirming ? qsTr("Silmeyi onayla") : qsTr("Sil")
        onTriggered: {
            if (configManager.confirmBeforeDelete && !menu.confirming) {
                Qt.callLater(function() {
                    menu.open()
                    menu.confirming = true
                })
                return
            }
            menu.deleteRequested()
        }
    }
}
