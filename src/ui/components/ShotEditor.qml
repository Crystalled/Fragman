import QtQuick
import Fragman.UI

// A screenshot that was just taken, to draw on before it is saved or copied.
Window {
    id: root

    property size shotSize
    readonly property real fit: Math.min(1, (root.width - 48) / Math.max(1, root.shotSize.width),
                                         (root.height - 112) / Math.max(1, root.shotSize.height))

    objectName: "shotEditor"
    title: "Fragman"
    color: Theme.canvas
    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint

    Component.onCompleted: Theme.fontSans = configManager.fontFamily
    onClosing: appCore.closeScreenshotEdit()

    Image {
        id: picture
        x: Math.round((root.width - width) / 2)
        y: 88 + Math.round((root.height - 112 - height) / 2)
        width: Math.round(root.shotSize.width * root.fit)
        height: Math.round(root.shotSize.height * root.fit)
        source: "image://shot/taken"
        mipmap: true
        cache: false
        sourceSize: Qt.size(4096, 4096)
    }

    Rectangle {
        anchors.fill: picture
        anchors.margins: -1
        color: "transparent"
        border.width: 1
        border.color: Theme.hairlineStrong
    }

    MarkupLayer {
        anchors.fill: picture
        barOffset: 18 - picture.y
        copyable: true
        onSaveRequested: function(strokes) { appCore.finishScreenshotEdit(strokes, true) }
        onCopyRequested: function(strokes) { appCore.finishScreenshotEdit(strokes, false) }
        onCancelled: appCore.closeScreenshotEdit()
    }
}
