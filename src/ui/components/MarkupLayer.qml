pragma ComponentBehavior: Bound

import QtQuick
import Fragman.UI

Item {
    id: layer

    readonly property string tool: configManager.markupTool
    readonly property color ink: configManager.markupColor
    property var strokes: []

    // A new screenshot can also be copied, and kept without a drawing.
    property bool copyable: false
    property real barOffset: 14
    readonly property bool ready: layer.copyable || layer.strokes.length > 0

    property bool shortcutsActive: true

    signal saveRequested(var strokes)
    signal copyRequested(var strokes)
    signal cancelled()

    function undo() {
        layer.strokes = layer.strokes.slice(0, -1)
        board.requestPaint()
    }

    Shortcut {
        sequences: windowKeys.keys.undo
        enabled: layer.shortcutsActive
        onActivated: layer.undo()
    }
    Shortcut {
        sequences: ["Escape"]
        enabled: layer.shortcutsActive
        onActivated: layer.cancelled()
    }
    Shortcut {
        sequences: windowKeys.keys.save
        enabled: layer.ready && layer.shortcutsActive
        onActivated: layer.saveRequested(layer.strokes)
    }
    Shortcut {
        sequences: windowKeys.keys.copy
        enabled: layer.copyable && layer.shortcutsActive
        onActivated: layer.copyRequested(layer.strokes)
    }

    Canvas {
        id: board

        property var current: null

        function drawStroke(ctx, stroke) {
            const pts = stroke.points
            const w = board.width
            const h = board.height
            const first = pts[0]
            const last = pts[pts.length - 1]
            ctx.strokeStyle = stroke.color
            ctx.lineWidth = Math.max(2, w * 0.0035)
            ctx.beginPath()
            if (stroke.tool === "box") {
                ctx.rect(Math.min(first.x, last.x) * w, Math.min(first.y, last.y) * h,
                         Math.abs(last.x - first.x) * w, Math.abs(last.y - first.y) * h)
            } else if (stroke.tool === "fill") {
                ctx.fillStyle = stroke.color
                ctx.fillRect(Math.min(first.x, last.x) * w, Math.min(first.y, last.y) * h,
                             Math.abs(last.x - first.x) * w, Math.abs(last.y - first.y) * h)
                return
            } else if (stroke.tool === "circle") {
                ctx.ellipse(Math.min(first.x, last.x) * w, Math.min(first.y, last.y) * h,
                            Math.abs(last.x - first.x) * w, Math.abs(last.y - first.y) * h)
            } else if (stroke.tool === "arrow") {
                const angle = Math.atan2((last.y - first.y) * h, (last.x - first.x) * w)
                const head = ctx.lineWidth * 5
                ctx.moveTo(first.x * w, first.y * h)
                ctx.lineTo(last.x * w, last.y * h)
                ctx.moveTo(last.x * w - head * Math.cos(angle - 0.5), last.y * h - head * Math.sin(angle - 0.5))
                ctx.lineTo(last.x * w, last.y * h)
                ctx.lineTo(last.x * w - head * Math.cos(angle + 0.5), last.y * h - head * Math.sin(angle + 0.5))
            } else {
                ctx.moveTo(first.x * w, first.y * h)
                for (let i = 1; i < pts.length; ++i)
                    ctx.lineTo(pts[i].x * w, pts[i].y * h)
            }
            ctx.stroke()
        }

        anchors.fill: parent
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.lineCap = "round"
            ctx.lineJoin = "round"
            for (let i = 0; i < layer.strokes.length; ++i)
                board.drawStroke(ctx, layer.strokes[i])
            if (board.current)
                board.drawStroke(ctx, board.current)
        }

        MouseArea {
            function pointAt(mouse) {
                return {
                    x: Math.max(0, Math.min(1, mouse.x / width)),
                    y: Math.max(0, Math.min(1, mouse.y / height))
                }
            }

            anchors.fill: parent
            cursorShape: Qt.CrossCursor
            preventStealing: true
            onPressed: function(mouse) {
                board.current = { tool: layer.tool, color: String(layer.ink), points: [pointAt(mouse)] }
            }
            onPositionChanged: function(mouse) {
                if (!board.current)
                    return
                if (board.current.tool === "pen")
                    board.current.points.push(pointAt(mouse))
                else
                    board.current.points = [board.current.points[0], pointAt(mouse)]
                board.requestPaint()
            }
            onReleased: {
                if (board.current && board.current.points.length > 1)
                    layer.strokes = layer.strokes.concat([board.current])
                board.current = null
                board.requestPaint()
            }
        }
    }

    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: layer.barOffset
        width: tools.width + 16
        height: 52
        radius: 5
        color: Theme.panel

        Row {
            id: tools
            anchors.centerIn: parent
            spacing: 6

            Repeater {
                model: [
                    { value: "pen", glyph: "pen", label: qsTr("Serbest çizim") },
                    { value: "line", glyph: "line", label: qsTr("Çizgi") },
                    { value: "arrow", glyph: "arrow", label: qsTr("Ok") },
                    { value: "box", glyph: "box", label: qsTr("Kutu") },
                    { value: "circle", glyph: "circle", label: qsTr("Daire") },
                    { value: "fill", glyph: "fill", label: qsTr("Dolu kutu") }
                ]
                delegate: StageButton {
                    required property var modelData
                    objectName: "markup_" + modelData.value
                    implicitHeight: 36
                    glyph: modelData.glyph
                    tip: modelData.label
                    primary: layer.tool === modelData.value
                    onClicked: configManager.markupTool = modelData.value
                }
            }

            Repeater {
                model: [Theme.primary, Theme.statusDanger, Theme.ink, "#070708"]
                delegate: Rectangle {
                    id: swatch
                    objectName: "markupColor_" + swatch.modelData
                    required property color modelData
                    width: 36
                    height: 36
                    radius: 4
                    color: "transparent"
                    border.width: Qt.colorEqual(layer.ink, swatch.modelData) ? 2 : 0
                    border.color: Theme.ink

                    Rectangle {
                        anchors.centerIn: parent
                        width: 18
                        height: 18
                        radius: 9
                        color: swatch.modelData
                        border.width: 1
                        border.color: Theme.hairlineStrong
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: configManager.markupColor = String(swatch.modelData)
                    }
                }
            }

            StageButton {
                implicitHeight: 36
                glyph: "restore"
                tip: qsTr("Geri al") + windowKeys.tips.undo
                enabled: layer.strokes.length > 0
                onClicked: layer.undo()
            }
            StageButton {
                implicitHeight: 36
                text: qsTr("Vazgeç")
                onClicked: layer.cancelled()
            }
            StageButton {
                objectName: "markupCopy"
                visible: layer.copyable
                implicitHeight: 36
                glyph: "copy"
                text: qsTr("Kopyala")
                onClicked: layer.copyRequested(layer.strokes)
            }
            StageButton {
                implicitHeight: 36
                objectName: "markupSave"
                primary: true
                text: qsTr("Kaydet")
                enabled: layer.ready
                onClicked: layer.saveRequested(layer.strokes)
            }
        }
    }
}
