pragma Singleton
import QtQuick

QtObject {
    readonly property color canvas: "#000000"
    readonly property color surface: "#121212"
    readonly property color surfaceCard: "#181818"
    readonly property color surfaceElevated: "#1F1F1F"
    readonly property color surfaceRaised: "#282828"
    readonly property color surfaceHover: "#242424"
    readonly property color surfacePressed: "#333333"

    readonly property color hairline: "#282828"
    readonly property color hairlineStrong: "#3E3E3E"
    readonly property int borderWidth: 1

    readonly property color primary: "#1ED760"
    readonly property color primaryHover: "#1FDF64"
    readonly property color primaryPressed: "#169C46"
    readonly property color textOnPrimary: "#000000"
    readonly property color ink: "#FFFFFF"
    readonly property color body: "#E5E5E5"
    readonly property color mute: "#B3B3B3"
    readonly property color faint: "#8A8A8A"

    readonly property color statusReady: "#1ED760"
    readonly property color statusDanger: "#F15E6C"
    readonly property color statusErrorBg: "#D00000"
    readonly property color statusWarning: "#FFC533"
    readonly property color statusInfo: "#57C1FF"

    readonly property color primarySubtle: Qt.rgba(0.118, 0.843, 0.376, 0.14)
    readonly property color warningSubtle: Qt.rgba(1.0, 0.773, 0.2, 0.14)
    readonly property int animFast: 110
    readonly property int animNormal: 160

    property string fontSans: "Inter"

    readonly property int topBarHeight: 46
    readonly property int sidebarWidth: 220
    readonly property int pillRadius: 999

    function cardRadius(preset) {
        if (preset === "sharp")
            return 4
        if (preset === "soft")
            return 12
        return 8
    }

    function controlRadius(preset) {
        if (preset === "sharp")
            return 4
        if (preset === "soft")
            return 12
        return 8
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
