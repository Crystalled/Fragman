pragma ComponentBehavior: Bound

import QtQuick
import ClipStudio.UI

Item {
    id: layer

    property string tool: "pen"
    property color ink: Theme.primary
    property var strokes: []

    signal finished(bool saved)

    function undo() {
        layer.strokes = layer.strokes.slice(0, -1)
        board.requestPaint()
    }

    function save() {
        layer.finished(layer.strokes.length > 0 && editorController.saveMarkup(layer.strokes).length > 0)
    }

    Shortcut {
        sequences: [StandardKey.Undo]
        onActivated: layer.undo()
    }
    Shortcut {
        sequences: ["Escape"]
        onActivated: layer.finished(false)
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
        anchors.topMargin: 14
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
                    { value: "pen", label: qsTr("Kalem") },
                    { value: "arrow", label: qsTr("Ok") },
                    { value: "box", label: qsTr("Kutu") }
                ]
                delegate: StageButton {
                    required property var modelData
                    implicitHeight: 36
                    text: modelData.label
                    primary: layer.tool === modelData.value
                    onClicked: layer.tool = modelData.value
                }
            }

            Repeater {
                model: [Theme.primary, Theme.statusDanger, Theme.ink]
                delegate: Rectangle {
                    id: swatch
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
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: layer.ink = swatch.modelData
                    }
                }
            }

            StageButton {
                implicitHeight: 36
                text: qsTr("Geri al")
                enabled: layer.strokes.length > 0
                onClicked: layer.undo()
            }
            StageButton {
                implicitHeight: 36
                text: qsTr("Vazgeç")
                onClicked: layer.finished(false)
            }
            StageButton {
                implicitHeight: 36
                primary: true
                text: qsTr("Kaydet")
                enabled: layer.strokes.length > 0
                onClicked: layer.save()
            }
        }
    }
}
