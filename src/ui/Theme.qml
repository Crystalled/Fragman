pragma Singleton
import QtQuick

QtObject {
    readonly property color canvas: "#070708"
    readonly property color surface: "#070708"
    readonly property color surfaceCard: "#121214"
    readonly property color surfaceElevated: "#1C1C1F"
    readonly property color surfaceRaised: "#2C2C30"
    readonly property color surfaceHover: "#232326"
    readonly property color surfacePressed: "#3A3A3F"

    readonly property color hairline: "#232326"
    readonly property color hairlineStrong: "#3D3D42"
    readonly property int borderWidth: 1

    readonly property color primary: "#FFD84A"
    readonly property color primaryHover: "#FFE27A"
    readonly property color primaryPressed: "#E3BC2E"
    readonly property color textOnPrimary: "#1C1500"
    readonly property color ink: "#FFFFFF"
    readonly property color body: "#E6E6E8"
    readonly property color mute: "#B4B4B8"
    readonly property color faint: "#8C8C92"

    readonly property color statusReady: "#FFD84A"
    readonly property color statusDanger: "#FF4B4B"
    readonly property color statusErrorBg: "#D00000"
    readonly property color statusWarning: "#FF9D42"
    readonly property color statusInfo: "#57C1FF"

    readonly property color primarySubtle: Qt.rgba(1.0, 0.847, 0.290, 0.14)
    readonly property color warningSubtle: Qt.rgba(1.0, 0.616, 0.259, 0.14)
    readonly property color panel: Qt.rgba(0.047, 0.047, 0.055, 0.88)
    readonly property color glass: Qt.rgba(1, 1, 1, 0.15)
    readonly property color glassHover: Qt.rgba(1, 1, 1, 0.24)
    readonly property color glassPressed: Qt.rgba(1, 1, 1, 0.10)
    readonly property color chip: Qt.rgba(1, 1, 1, 0.10)
    readonly property color divider: Qt.rgba(1, 1, 1, 0.09)
    readonly property color dim: Qt.rgba(1, 1, 1, 0.55)
    readonly property int animFast: 110
    readonly property int animNormal: 160

    property string fontSans: "Barlow"

    readonly property int topBarHeight: 48
    readonly property int pillRadius: 4

    function cardRadius(preset) {
        if (preset === "sharp")
            return 0
        if (preset === "soft")
            return 10
        return 4
    }

    function controlRadius(preset) {
        if (preset === "sharp")
            return 0
        if (preset === "soft")
            return 10
        return 4
    }

    function sectionPadding(density) {
        return density === "compact" ? 18 : 28
    }

    function controlHeight(density) {
        return density === "compact" ? 34 : 38
    }

    function formatTimecode(sec) {
        var mins = 0
        var rem = 0
        var whole = 0
        var tenths = 0
        if (!sec || sec < 0)
            sec = 0
        mins = Math.floor(sec / 60)
        rem = sec - (mins * 60)
        whole = Math.floor(rem)
        tenths = Math.floor((rem - whole) * 10)
        return (mins < 10 ? "0" : "") + mins + ":" +
               (whole < 10 ? "0" : "") + whole + "." + tenths
    }
}
