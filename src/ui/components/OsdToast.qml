pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ClipStudio.UI

Item {
    id: osdOverlay

    property real progressFraction: 0.0
    property int topInset: 0

    readonly property bool showing: appCore.osdVisible && !appCore.nativeOsdActive
    readonly property bool ringProgress: configManager.osdProgressStyle !== "bar"
    readonly property bool translucent: configManager.osdGlassEffect || configManager.osdBlur !== "off"
    readonly property string position: configManager.osdPosition
    readonly property bool isLeft: position === "top_left" || position === "bottom_left"
    readonly property bool isBottom: position === "bottom_left" || position === "bottom_right"
    readonly property real scaleFactor: configManager.osdSize === "small"
        ? 0.85
        : (configManager.osdSize === "large" ? 1.18 : 1.0)
    readonly property real targetOpacity: Math.max(0.4, Math.min(1.0, configManager.osdOpacityPct / 100.0))
    readonly property bool hasDetail: appCore.osdDetail.length > 0

    readonly property color accentColor: {
        if (appCore.osdKind === "record" || appCore.osdKind === "error")
            return Theme.statusDanger
        if (appCore.osdKind === "bookmark" || appCore.osdKind === "warning")
            return Theme.statusWarning
        if (appCore.osdKind === "screenshot")
            return "#38BDF8"
        if (appCore.osdKind === "replay_off")
            return "#9AA4B2"
        if (appCore.osdKind === "info")
            return Theme.statusInfo
        return Theme.statusReady
    }

    function restartProgressAnim() {
        progressAnim.stop()
        if (osdOverlay.showing) {
            osdOverlay.progressFraction = 1.0
            progressAnim.start()
        } else {
            osdOverlay.progressFraction = 0.0
        }
    }

    Component.onCompleted: osdOverlay.restartProgressAnim()

    Connections {
        target: appCore
        function onOsdChanged() {
            osdOverlay.restartProgressAnim()
        }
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
    visible: !appCore.nativeOsdActive && toastCard.opacity > 0.01

    Rectangle {
        id: toastCard

        readonly property real sf: osdOverlay.scaleFactor
        readonly property real iconSize: Math.round(26 * sf)

        implicitHeight: Math.round(40 * sf)
        width: Math.min(Math.round(380 * sf), Math.max(Math.round(168 * sf), osdOverlay.width - 36),
                        Math.max(Math.round(168 * sf), Math.ceil(textRow.implicitWidth + implicitHeight * 0.5 + (13 + 2.6 + 11 + 18) * sf)))
        radius: height * 0.5
        color: osdOverlay.translucent ? Qt.rgba(4 / 255, 4 / 255, 6 / 255, 0.72) : Qt.rgba(4 / 255, 4 / 255, 6 / 255, 0.96)
        border.width: 1
        border.color: osdOverlay.translucent ? Qt.rgba(1, 1, 1, 0.30) : Qt.rgba(1, 1, 1, 0.09)
        opacity: appCore.osdVisible ? osdOverlay.targetOpacity : 0.0

        anchors.top: osdOverlay.isBottom ? undefined : parent.top
        anchors.bottom: osdOverlay.isBottom ? parent.bottom : undefined
        anchors.left: osdOverlay.isLeft ? parent.left : undefined
        anchors.right: osdOverlay.isLeft ? undefined : parent.right
        anchors.margins: 18
        anchors.topMargin: 18 + osdOverlay.topInset

        Behavior on opacity {
            NumberAnimation {
                duration: appCore.osdVisible ? 165 : 140
                easing.type: appCore.osdVisible ? Easing.OutCubic : Easing.InCubic
            }
        }

        transform: Translate {
            x: appCore.osdVisible ? 0 : (osdOverlay.isLeft ? -24 : 24)
            Behavior on x {
                NumberAnimation {
                    duration: appCore.osdVisible ? 165 : 140
                    easing.type: appCore.osdVisible ? Easing.OutCubic : Easing.InCubic
                }
            }
        }

        Rectangle {
            visible: configManager.osdGlassEffect
            anchors.fill: parent
            radius: parent.radius
            gradient: Gradient {
                GradientStop { position: 0.0; color: Qt.rgba(1, 1, 1, 0.19) }
                GradientStop { position: 0.42; color: Qt.rgba(1, 1, 1, 0.04) }
                GradientStop { position: 0.65; color: "transparent" }
            }
        }

        HoverHandler {
            id: cardHover
        }

        Rectangle {
            id: iconDisc
            x: toastCard.height * 0.5 - width * 0.5
            anchors.verticalCenter: parent.verticalCenter
            width: toastCard.iconSize
            height: width
            radius: width * 0.5
            color: Qt.rgba(osdOverlay.accentColor.r, osdOverlay.accentColor.g, osdOverlay.accentColor.b, osdOverlay.translucent ? 0.25 : 0.19)

            Canvas {
                id: glyphCanvas
                anchors.fill: parent

                property string kindVal: appCore.osdKind
                property color accentVal: osdOverlay.accentColor
                property real sf: toastCard.sf * 0.95
                onKindValChanged: requestPaint()
                onAccentValChanged: requestPaint()
                onSfChanged: requestPaint()

                onPaint: {
                    var ctx = getContext("2d")
                    var w = width
                    var h = height
                    var cx = w * 0.5
                    var cy = h * 0.5
                    var r = w * 0.34
                    var ink = kindVal === "replay_off" ? "#C8D0DA" : Qt.lighter(accentVal, 1.15)
                    ctx.clearRect(0, 0, w, h)
                    ctx.strokeStyle = ink
                    ctx.fillStyle = ink
                    ctx.lineWidth = Math.max(1.3, 1.6 * sf)
                    ctx.lineCap = "round"
                    ctx.lineJoin = "round"

                    if (kindVal === "replay" || kindVal === "replay_off") {
                        ctx.beginPath()
                        ctx.arc(cx, cy, r, -0.35 * Math.PI, 0.45 * Math.PI)
                        ctx.stroke()
                        ctx.beginPath()
                        ctx.arc(cx, cy, r, 0.65 * Math.PI, 1.45 * Math.PI)
                        ctx.stroke()
                        ctx.beginPath()
                        ctx.arc(cx, cy, r * 0.28, 0, 2 * Math.PI)
                        ctx.fill()
                        if (kindVal === "replay_off") {
                            ctx.strokeStyle = "#F15E6C"
                            ctx.beginPath()
                            ctx.moveTo(cx - r * 0.95, cy + r * 0.95)
                            ctx.lineTo(cx + r * 0.95, cy - r * 0.95)
                            ctx.stroke()
                        }
                    } else if (kindVal === "clip") {
                        let fw = w * 0.58
                        let fh = h * 0.48
                        ctx.strokeRect(cx - fw * 0.5, cy - fh * 0.5, fw, fh)
                        let tri = 2.6 * sf
                        ctx.beginPath()
                        ctx.moveTo(cx - tri * 0.45, cy - tri * 0.8)
                        ctx.lineTo(cx - tri * 0.45, cy + tri * 0.8)
                        ctx.lineTo(cx + tri * 0.85, cy)
                        ctx.closePath()
                        ctx.fill()
                    } else if (kindVal === "screenshot") {
                        let b = w * 0.30
                        let arm = 3.0 * sf
                        ctx.beginPath()
                        ctx.moveTo(cx - b, cy - b + arm); ctx.lineTo(cx - b, cy - b); ctx.lineTo(cx - b + arm, cy - b)
                        ctx.moveTo(cx + b - arm, cy - b); ctx.lineTo(cx + b, cy - b); ctx.lineTo(cx + b, cy - b + arm)
                        ctx.moveTo(cx + b, cy + b - arm); ctx.lineTo(cx + b, cy + b); ctx.lineTo(cx + b - arm, cy + b)
                        ctx.moveTo(cx - b + arm, cy + b); ctx.lineTo(cx - b, cy + b); ctx.lineTo(cx - b, cy + b - arm)
                        ctx.stroke()
                        ctx.beginPath()
                        ctx.arc(cx, cy, 2.0 * sf, 0, 2 * Math.PI)
                        ctx.fill()
                    } else if (kindVal === "record") {
                        ctx.beginPath()
                        ctx.arc(cx, cy, r * 0.92, 0, 2 * Math.PI)
                        ctx.stroke()
                        ctx.beginPath()
                        ctx.arc(cx, cy, r * 0.48, 0, 2 * Math.PI)
                        ctx.fill()
                    } else if (kindVal === "bookmark") {
                        let bw = w * 0.36
                        let bh = h * 0.54
                        ctx.beginPath()
                        ctx.moveTo(cx - bw * 0.5, cy - bh * 0.5)
                        ctx.lineTo(cx + bw * 0.5, cy - bh * 0.5)
                        ctx.lineTo(cx + bw * 0.5, cy + bh * 0.5)
                        ctx.lineTo(cx, cy + bh * 0.16)
                        ctx.lineTo(cx - bw * 0.5, cy + bh * 0.5)
                        ctx.closePath()
                        ctx.stroke()
                    } else if (kindVal === "success") {
                        ctx.beginPath()
                        ctx.moveTo(cx - 4.0 * sf, cy + 0.3 * sf)
                        ctx.lineTo(cx - 1.0 * sf, cy + 3.2 * sf)
                        ctx.lineTo(cx + 4.2 * sf, cy - 3.0 * sf)
                        ctx.stroke()
                    } else if (kindVal === "error") {
                        let d = 3.4 * sf
                        ctx.beginPath()
                        ctx.moveTo(cx - d, cy - d); ctx.lineTo(cx + d, cy + d)
                        ctx.moveTo(cx + d, cy - d); ctx.lineTo(cx - d, cy + d)
                        ctx.stroke()
                    } else if (kindVal === "warning") {
                        ctx.beginPath()
                        ctx.moveTo(cx, cy - 3.8 * sf)
                        ctx.lineTo(cx, cy + 0.8 * sf)
                        ctx.stroke()
                        ctx.beginPath()
                        ctx.arc(cx, cy + 3.4 * sf, 1.0 * sf, 0, 2 * Math.PI)
                        ctx.fill()
                    } else {
                        ctx.beginPath()
                        ctx.arc(cx, cy, r * 0.9, 0, 2 * Math.PI)
                        ctx.stroke()
                        ctx.beginPath()
                        ctx.moveTo(cx, cy - 0.6 * sf)
                        ctx.lineTo(cx, cy + 2.8 * sf)
                        ctx.stroke()
                        ctx.beginPath()
                        ctx.arc(cx, cy - 2.8 * sf, 0.9 * sf, 0, 2 * Math.PI)
                        ctx.fill()
                    }
                }
            }
        }

        Canvas {
            id: ringCanvas
            visible: osdOverlay.ringProgress
            anchors.centerIn: iconDisc
            width: iconDisc.width + Math.round(2 * 2.6 * toastCard.sf) + 4
            height: width

            property real frac: osdOverlay.ringProgress ? osdOverlay.progressFraction : 0.0
            property color accentVal: osdOverlay.accentColor
            onFracChanged: requestPaint()
            onAccentValChanged: requestPaint()

            onPaint: {
                var ctx = getContext("2d")
                var lw = Math.max(1.4, 1.7 * toastCard.sf)
                var r = (iconDisc.width * 0.5) + 2.6 * toastCard.sf
                var c = width * 0.5
                ctx.clearRect(0, 0, width, height)
                ctx.lineWidth = lw
                ctx.strokeStyle = Qt.rgba(1, 1, 1, 0.10)
                ctx.beginPath()
                ctx.arc(c, c, r, 0, 2 * Math.PI)
                ctx.stroke()
                if (frac > 0) {
                    ctx.strokeStyle = accentVal
                    ctx.lineCap = "round"
                    ctx.beginPath()
                    ctx.arc(c, c, r, -Math.PI / 2, -Math.PI / 2 + 2 * Math.PI * frac, false)
                    ctx.stroke()
                }
            }
        }

        Item {
            visible: !osdOverlay.ringProgress && osdOverlay.progressFraction > 0.0
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.leftMargin: toastCard.radius
            anchors.rightMargin: toastCard.radius
            anchors.bottomMargin: 1
            height: Math.max(1.5, 2 * toastCard.sf)

            Rectangle {
                anchors.fill: parent
                radius: height * 0.5
                color: Qt.rgba(1, 1, 1, 0.07)
            }

            Rectangle {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: parent.width * Math.max(0.0, Math.min(1.0, osdOverlay.progressFraction))
                radius: height * 0.5
                color: Qt.rgba(osdOverlay.accentColor.r, osdOverlay.accentColor.g, osdOverlay.accentColor.b, 0.88)
            }
        }

        RowLayout {
            id: textRow
            x: toastCard.height * 0.5 + (13 + 2.6 + 11) * toastCard.sf
            anchors.verticalCenter: parent.verticalCenter
            width: toastCard.width - x - Math.round(18 * toastCard.sf)
            spacing: Math.round(7 * toastCard.sf)

            Text {
                Layout.maximumWidth: textRow.width
                text: appCore.osdTitle
                font.family: Theme.fontSans
                font.pixelSize: Math.max(10, Math.round(12.5 * toastCard.sf))
                font.weight: Font.DemiBold
                color: "#F6F8FA"
                elide: Text.ElideRight
                maximumLineCount: 1
            }

            Text {
                visible: osdOverlay.hasDetail
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: appCore.osdDetail
                font.family: Theme.fontSans
                font.pixelSize: Math.max(10, Math.round(12 * toastCard.sf))
                color: osdOverlay.translucent ? "#D0D7E2" : "#98A2B0"
                elide: Text.ElideRight
                maximumLineCount: 1
            }
        }

        Button {
            id: closeBtn

            visible: cardHover.hovered
            anchors.right: parent.right
            anchors.rightMargin: Math.round(8 * toastCard.sf)
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: Math.round(24 * toastCard.sf)
            implicitHeight: implicitWidth
            padding: 0
            onClicked: appCore.dismissOsdNotification()

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }

            contentItem: Text {
                text: "×"
                font.family: Theme.fontSans
                font.pixelSize: Math.max(11, Math.round(14 * toastCard.sf))
                font.weight: Font.DemiBold
                color: closeBtn.hovered ? Theme.ink : Theme.mute
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }

            background: Rectangle {
                radius: width * 0.5
                color: closeBtn.hovered ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(0, 0, 0, 0.55)
            }
        }
    }
}
