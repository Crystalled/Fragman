import QtQuick
import Fragman.UI

// Shows what a click or the space bar just did to the video, then fades away.
Item {
    id: pulse

    property bool playing: false

    function toggle(player) {
        if (!player)
            return
        pulse.playing = !player.playing
        player.togglePlayPause()
        fade.restart()
    }

    anchors.centerIn: parent
    width: 84
    height: 84
    opacity: 0
    visible: opacity > 0

    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: Qt.rgba(0.027, 0.027, 0.031, 0.62)
    }
    GlyphIcon {
        anchors.centerIn: parent
        width: 34
        height: 34
        name: pulse.playing ? "play" : "pause"
        tint: Theme.ink
    }

    ParallelAnimation {
        id: fade
        NumberAnimation { target: pulse; property: "scale"; from: 0.8; to: 1.25; duration: 520; easing.type: Easing.OutCubic }
        SequentialAnimation {
            PropertyAction { target: pulse; property: "opacity"; value: 1 }
            PauseAnimation { duration: 140 }
            NumberAnimation { target: pulse; property: "opacity"; to: 0; duration: 380; easing.type: Easing.InOutQuad }
        }
    }
}
