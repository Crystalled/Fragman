pragma ComponentBehavior: Bound

import QtQuick

Canvas {
    id: icon

    property string name: ""
    property color tint: "#FFFFFF"

    readonly property var shapes: ({
        star: { d: "M8 1.9 L9.9 5.8 L14.2 6.4 L11.1 9.4 L11.8 13.7 L8 11.7 L4.2 13.7 L4.9 9.4 L1.8 6.4 L6.1 5.8 Z" },
        starFilled: { d: "M8 1.9 L9.9 5.8 L14.2 6.4 L11.1 9.4 L11.8 13.7 L8 11.7 L4.2 13.7 L4.9 9.4 L1.8 6.4 L6.1 5.8 Z", fill: true },
        more: { d: "M2.2 8 h0.02 M8 8 h0.02 M13.8 8 h0.02", w: 2.4 },
        play: { d: "M4 2.2 L13.5 8 L4 13.8 Z", fill: true },
        pause: { d: "M4 2.5 h2.6 v11 h-2.6 Z M9.4 2.5 h2.6 v11 h-2.6 Z", fill: true },
        grid: { d: "M2.5 2.5 h4 v4 h-4 Z M9.5 2.5 h4 v4 h-4 Z M2.5 9.5 h4 v4 h-4 Z M9.5 9.5 h4 v4 h-4 Z" },
        copy: { d: "M2.5 2.5 h7.5 v7.5 h-7.5 Z M12.2 5.8 h1.3 v7.7 h-7.7 v-1.3" },
        save: { d: "M8 1.8 V9.6 M4.9 6.6 L8 9.7 L11.1 6.6 M2.2 10.2 V13.6 H13.8 V10.2", w: 1.6 },
        check: { d: "M2.8 8.6 L6.4 12 L13.2 4.4", w: 1.9 },
        trash: { d: "M2.8 4.2 h10.4 M6 4 V2.4 h4 V4 M4.2 4.4 l0.6 9.2 h6.4 l0.6 -9.2 M6.8 7 v4 M9.2 7 v4" },
        restore: { d: "M5.6 2.6 L2.6 5.6 L5.6 8.6 M2.8 5.6 H9.4 A3.9 3.9 0 0 1 9.4 13.4 H5", w: 1.6 },
        crop: { d: "M4.5 1.5 v10 h10 M1.5 4.5 h10 v10" },
        pen: { d: "M3 13 L3.8 10 L10.5 3.2 L12.8 5.5 L6 12.2 Z" },
        line: { d: "M3 13 L13 3", w: 1.8 },
        arrow: { d: "M3 13 L13 3 M6.6 3 H13 V9.4", w: 1.7 },
        box: { d: "M2.5 3.5 h11 v9 h-11 Z", w: 1.6 },
        circle: { d: "M13.5 8 A5.5 5.5 0 1 1 2.5 8 A5.5 5.5 0 1 1 13.5 8 Z", w: 1.6 },
        fill: { d: "M2.5 4.5 h11 v7 h-11 Z", fill: true },
        search: { d: "M11 7 A4 4 0 1 1 3 7 A4 4 0 1 1 11 7 M10 10 L13.6 13.6" },
        volume: { d: "M2.5 6 h2.4 L8 3.2 v9.6 L4.9 10 h-2.4 Z M10.4 5.8 Q12 8 10.4 10.2 M12.3 4 Q15 8 12.3 12" },
        muted: { d: "M2.5 6 h2.4 L8 3.2 v9.6 L4.9 10 h-2.4 Z M10.6 6 L14 10 M14 6 L10.6 10" },
        back: { d: "M9.8 3 L4.8 8 L9.8 13", w: 1.8 },
        forward: { d: "M6.2 3 L11.2 8 L6.2 13", w: 1.8 },
        up: { d: "M3 9.8 L8 4.8 L13 9.8", w: 1.8 },
        down: { d: "M3 6.2 L8 11.2 L13 6.2", w: 1.8 },
        stepBack: { d: "M12 3 L6.5 8 L12 13 M4 3 v10", w: 1.7 },
        stepForward: { d: "M4 3 L9.5 8 L4 13 M12 3 v10", w: 1.7 },
        bookmark: { d: "M4.5 2.5 h7 v11 L8 10.6 L4.5 13.5 Z" },
        bookmarkOff: { d: "M4.5 6 v7.5 L8 10.6 L11.5 13.5 V9.5 M6 2.5 h5.5 v3.5 M2.5 2 L13.5 13" },
        close: { d: "M4 4 L12 12 M12 4 L4 12", w: 1.7 },
        popout: { d: "M9 2.5 h4.5 V7 M13.5 2.5 L8 8 M6.5 4 H2.5 v9.5 H12 V9.5" },
        full: { d: "M2.5 6 V2.5 H6 M10 2.5 h3.5 V6 M13.5 10 v3.5 H10 M6 13.5 H2.5 V10", w: 1.7 },
        window: { d: "M6 2.5 V6 H2.5 M13.5 6 H10 V2.5 M10 13.5 V10 h3.5 M2.5 10 H6 v3.5", w: 1.7 },
        folder: { d: "M2 3.8 h4.2 l1.5 1.8 H14 V12.8 H2 Z" },
        link: { d: "M6.5 9.5 L9.5 6.5 M7.5 4.5 L9 3 Q11 1.6 12.8 3.2 Q14.4 5 13 7 L11.5 8.5 M8.5 11.5 L7 13 Q5 14.4 3.2 12.8 Q1.6 11 3 9 L4.5 7.5" },
        clip: { d: "M1.8 3.5 h12.4 v9 h-12.4 Z M6.8 6.2 L10 8 L6.8 9.8 Z" },
        replay: { d: "M13.5 8 A5.5 5.5 0 1 1 11.6 3.8 M11.8 1.4 v2.7 h-2.7 M8 5.4 v2.9 l2 1.2" },
        shot: { d: "M1.8 5 V2.5 H4.5 M11.5 2.5 h2.7 V5 M14.2 11 v2.5 h-2.7 M4.5 13.5 H1.8 V11 M8 8 h0.02", w: 1.8 },
        record: { d: "M12.5 8 A4.5 4.5 0 1 1 3.5 8 A4.5 4.5 0 1 1 12.5 8 Z", fill: true },
        alert: { d: "M8 2.8 v6 M8 12.6 h0.02", w: 2.2 },
        info: { d: "M8 7.2 v6 M8 3.4 h0.02", w: 2.2 }
    })

    implicitWidth: 16
    implicitHeight: 16
    antialiasing: true
    onNameChanged: requestPaint()
    onTintChanged: requestPaint()
    onPaint: {
        const shape = icon.shapes[icon.name]
        const ctx = getContext("2d")
        ctx.reset()
        if (!shape)
            return
        ctx.scale(width / 16, height / 16)
        ctx.lineWidth = shape.w || 1.5
        ctx.lineCap = "round"
        ctx.lineJoin = "round"
        ctx.strokeStyle = icon.tint
        ctx.fillStyle = icon.tint
        ctx.path = shape.d
        if (shape.fill)
            ctx.fill()
        else
            ctx.stroke()
    }
}
