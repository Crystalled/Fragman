pragma ComponentBehavior: Bound

import QtQuick
import Fragman.UI

Item {
    id: osdOverlay

    property real progressFraction: 0.0
    property int topInset: 0

    readonly property bool showing: appCore.osdVisible && !appCore.nativeOsdActive
    readonly property bool translucent: configManager.osdGlassEffect || configManager.osdBlur !== "off"
    readonly property bool isLeft: configManager.osdPosition.endsWith("left")
    readonly property bool isBottom: configManager.osdPosition.startsWith("bottom")
    readonly property real sf: configManager.osdSize === "small" ? 0.85 : (configManager.osdSize === "large" ? 1.18 : 1.0)
    readonly property bool alarming: appCore.osdKind === "record" || appCore.osdKind === "error"
    readonly property bool quiet: appCore.osdKind === "replay_off" || appCore.osdKind === "info"
    readonly property color accent: osdOverlay.alarming ? Theme.statusDanger : Theme.primary
    readonly property string glyph: ({
        clip: "clip", replay: "replay", replay_off: "replay", screenshot: "shot", record: "record",
        bookmark: "bookmark", success: "check", error: "close", warning: "alert"
    })[appCore.osdKind] || "info"

    function restartProgressAnim() {
        progressAnim.stop()
        osdOverlay.progressFraction = osdOverlay.showing ? 1.0 : 0.0
        if (osdOverlay.showing)
            progressAnim.start()
    }

    Component.onCompleted: osdOverlay.restartProgressAnim()

    Connections {
        target: appCore
        function onOsdChanged() { osdOverlay.restartProgressAnim() }
    }

    NumberAnimation {
        id: progressAnim
        target: osdOverlay
        property: "progressFraction"
        from: 1.0
        to: 0.0
        duration: Math.max(800, configManager.osdDurationMs)
    }

    anchors.fill: parent
    visible: !appCore.nativeOsdActive && card.opacity > 0.01

    Rectangle {
        id: card

        width: Math.max(180 * osdOverlay.sf, Math.min(380 * osdOverlay.sf, texts.x + texts.implicitWidth + 20 * osdOverlay.sf))
        height: Math.round(58 * osdOverlay.sf)
        radius: 5
        color: Qt.rgba(0.035, 0.035, 0.043, osdOverlay.translucent ? 0.74 : 0.96)
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, osdOverlay.translucent ? 0.28 : 0.09)
        opacity: appCore.osdVisible ? Math.max(0.4, Math.min(1.0, configManager.osdOpacityPct / 100.0)) : 0.0

        anchors.top: osdOverlay.isBottom ? undefined : parent.top
        anchors.bottom: osdOverlay.isBottom ? parent.bottom : undefined
        anchors.left: osdOverlay.isLeft ? parent.left : undefined
        anchors.right: osdOverlay.isLeft ? undefined : parent.right
        anchors.margins: 18
        anchors.topMargin: 18 + osdOverlay.topInset

        Behavior on opacity { NumberAnimation { duration: 150; easing.type: Easing.OutCubic } }

        transform: Translate {
            x: appCore.osdVisible ? 0 : (osdOverlay.isLeft ? -24 : 24)
            Behavior on x { NumberAnimation { duration: 150; easing.type: Easing.OutCubic } }
        }

        TapHandler {
            onTapped: appCore.dismissOsdNotification()
        }

        Rectangle {
            id: tile
            x: Math.round((card.height - width) / 2)
            y: x
            width: Math.round(36 * osdOverlay.sf)
            height: width
            radius: 4
            color: osdOverlay.alarming ? Theme.statusErrorBg
                : (osdOverlay.quiet ? Theme.surfacePressed
                    : (appCore.osdKind === "warning" ? Theme.statusWarning : Theme.primary))

            GlyphIcon {
                anchors.centerIn: parent
                width: Math.round(20 * osdOverlay.sf)
                height: width
                name: osdOverlay.glyph
                tint: osdOverlay.alarming || osdOverlay.quiet ? Theme.ink : Theme.textOnPrimary
            }

            Rectangle {
                visible: appCore.osdKind === "replay_off"
                anchors.centerIn: parent
                width: parent.width * 0.62
                height: 2
                rotation: -45
                antialiasing: true
                color: Theme.statusDanger
            }
        }

        Canvas {
            id: outline

            readonly property real fraction: osdOverlay.progressFraction

            visible: configManager.osdProgressStyle !== "bar"
            anchors.centerIn: tile
            width: tile.width + 10
            height: width
            onFractionChanged: if (visible) requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                const side = width - 4
                ctx.reset()
                ctx.strokeStyle = osdOverlay.accent
                ctx.lineWidth = 2
                let left = side * 4 * outline.fraction
                const corners = [[2 + side / 2, 2], [2 + side, 2], [2 + side, 2 + side], [2, 2 + side], [2, 2], [2 + side / 2, 2]]
                ctx.beginPath()
                ctx.moveTo(corners[0][0], corners[0][1])
                for (let i = 1; i < corners.length && left > 0; ++i) {
                    const dx = corners[i][0] - corners[i - 1][0]
                    const dy = corners[i][1] - corners[i - 1][1]
                    const length = Math.abs(dx) + Math.abs(dy)
                    const part = Math.min(1, left / length)
                    ctx.lineTo(corners[i - 1][0] + dx * part, corners[i - 1][1] + dy * part)
                    left -= length
                }
                ctx.stroke()
            }
        }

        Rectangle {
            visible: configManager.osdProgressStyle === "bar"
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            width: parent.width * osdOverlay.progressFraction
            height: 3
            color: osdOverlay.accent
        }

        Column {
            id: texts
            x: tile.x + tile.width + Math.round(14 * osdOverlay.sf)
            anchors.verticalCenter: parent.verticalCenter

            Text {
                textFormat: Text.PlainText
                width: Math.min(implicitWidth, 290 * osdOverlay.sf)
                text: appCore.osdTitle
                font: appCore.titleFont(Math.round((detail.visible ? 21 : 23) * osdOverlay.sf))
                color: Theme.ink
                elide: Text.ElideRight
            }

            Text {
                id: detail
                textFormat: Text.PlainText
                visible: text.length > 0
                width: Math.min(implicitWidth, 290 * osdOverlay.sf)
                text: appCore.osdDetail
                font.family: Theme.fontSans
                font.pixelSize: Math.round(12.5 * osdOverlay.sf)
                font.weight: Font.Medium
                color: Theme.mute
                elide: Text.ElideRight
            }
        }
    }
}
