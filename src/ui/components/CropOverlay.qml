pragma ComponentBehavior: Bound

import QtQuick
import Fragman.UI

Item {
    id: overlay

    // Zero keeps both sides free, any other value locks width / height.
    property real aspect: 0
    readonly property real lockedRatio: overlay.aspect > 0
        ? overlay.aspect * Math.max(1, editorController.height) / Math.max(1, editorController.width)
        : 0

    component Shade: Rectangle {
        color: Qt.rgba(0, 0, 0, 0.62)
    }

    Shade { width: parent.width; height: frame.y }
    Shade { y: frame.y + frame.height; width: parent.width; height: Math.max(0, parent.height - y) }
    Shade { y: frame.y; width: frame.x; height: frame.height }
    Shade { x: frame.x + frame.width; y: frame.y; width: Math.max(0, parent.width - x); height: frame.height }

    Rectangle {
        id: frame
        x: editorController.cropX * overlay.width
        y: editorController.cropY * overlay.height
        width: editorController.cropW * overlay.width
        height: editorController.cropH * overlay.height
        color: "transparent"
        border.width: 2
        border.color: Theme.primary

        Repeater {
            model: 4

            Rectangle {
                required property int index
                x: index < 2 ? Math.round(frame.width * (index + 1) / 3) : 0
                y: index < 2 ? 0 : Math.round(frame.height * (index - 1) / 3)
                width: index < 2 ? 1 : frame.width
                height: index < 2 ? frame.height : 1
                color: Qt.rgba(1, 1, 1, 0.24)
            }
        }

        MouseArea {
            property real grabX: 0
            property real grabY: 0

            anchors.fill: parent
            cursorShape: Qt.SizeAllCursor
            onPressed: function(mouse) {
                grabX = mouse.x
                grabY = mouse.y
            }
            onPositionChanged: function(mouse) {
                if (!pressed)
                    return
                const point = mapToItem(overlay, mouse.x, mouse.y)
                editorController.setCropNormalized(
                    Math.max(0, Math.min(1 - editorController.cropW, (point.x - grabX) / overlay.width)),
                    Math.max(0, Math.min(1 - editorController.cropH, (point.y - grabY) / overlay.height)),
                    editorController.cropW, editorController.cropH)
            }
        }

        Repeater {
            model: 4

            Rectangle {
                id: handle

                required property int index
                readonly property bool rightSide: handle.index % 2 === 1
                readonly property bool bottomSide: handle.index > 1

                x: handle.rightSide ? frame.width - width : 0
                y: handle.bottomSide ? frame.height - height : 0
                width: 16
                height: 16
                radius: 2
                color: Theme.primary

                MouseArea {
                    property real anchorX: 0
                    property real anchorY: 0

                    anchors.fill: parent
                    anchors.margins: -8
                    cursorShape: handle.rightSide === handle.bottomSide ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                    onPressed: {
                        anchorX = editorController.cropX + (handle.rightSide ? 0 : editorController.cropW)
                        anchorY = editorController.cropY + (handle.bottomSide ? 0 : editorController.cropH)
                    }
                    onPositionChanged: function(mouse) {
                        if (!pressed)
                            return
                        const point = mapToItem(overlay, mouse.x, mouse.y)
                        const roomW = handle.rightSide ? 1 - anchorX : anchorX
                        const roomH = handle.bottomSide ? 1 - anchorY : anchorY
                        const side = handle.rightSide ? 1 : -1
                        const down = handle.bottomSide ? 1 : -1
                        let w = Math.max(0.05, Math.min(roomW, (point.x / overlay.width - anchorX) * side))
                        let h = Math.max(0.05, Math.min(roomH, (point.y / overlay.height - anchorY) * down))
                        if (overlay.lockedRatio > 0) {
                            w = Math.min(Math.max(w, h * overlay.lockedRatio), roomW, roomH * overlay.lockedRatio)
                            h = w / overlay.lockedRatio
                        }
                        editorController.setCropNormalized(
                            handle.rightSide ? anchorX : anchorX - w,
                            handle.bottomSide ? anchorY : anchorY - h, w, h)
                    }
                }
            }
        }
    }

    Rectangle {
        x: frame.x + 8
        y: frame.y + 8
        visible: frame.width > 110 && frame.height > 44
        width: sizeLabel.implicitWidth + 14
        height: 26
        radius: 3
        color: Theme.canvas

        Text {
            id: sizeLabel
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: editorController.cropDimensionsText
            font.family: Theme.fontSans
            font.pixelSize: 14
            font.weight: Font.DemiBold
            color: Theme.ink
        }
    }
}
