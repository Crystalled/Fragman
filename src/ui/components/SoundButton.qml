pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import Fragman.UI

// One small live bar for every recorded track. Pointing at it opens the full meters and their switches.
Button {
    id: control

    property bool measuring: false
    property bool compact: false
    // Opened by a click, so it stays until the next one.
    property bool pinned: false
    property var levels: [0, 0, 0, 0]
    readonly property string micName: {
        const track = configManager.audioTracks.find(track => track.role === "mic")
        const chosen = track ? track.sourceId || "" : ""
        const mic = (appCore.availableAudioSources || []).find(
            source => source.isInput && (chosen.length > 0 && chosen !== "default" ? source.id === chosen : source.isDefault))
        // Windows writes "Microphone (name of the device)".
        return mic ? mic.name.replace(/^.*?\((.+)\)$/, "$1") : ""
    }
    readonly property var rows: [
        { role: "game", label: qsTr("Oyun"), hint: qsTr("Yalnızca oyunlar") },
        { role: "chat", label: qsTr("Sohbet"), hint: qsTr("Sesli sohbet uygulamaları") },
        { role: "system", label: qsTr("Diğer sesler"), hint: qsTr("Tarayıcı, müzik ve diğerleri") },
        { role: "mic", label: qsTr("Mikrofon"), hint: control.micName }
    ].map(row => Object.assign(row, { track: configManager.audioTracks.findIndex(track => track.role === row.role) }))
        .filter(row => row.track >= 0)

    function trackOn(track) {
        return configManager.audioTracks[track].enabled
    }

    implicitHeight: 42
    implicitWidth: Math.ceil(content.implicitWidth) + 34
    padding: 0
    focusPolicy: Qt.TabFocus
    onClicked: {
        openTimer.stop()
        closeTimer.stop()
        control.pinned = !control.pinned
        if (control.pinned)
            panel.open()
        else
            panel.close()
    }
    onVisibleChanged: if (!visible) panel.close()
    Component.onDestruction: appCore.stopAudioLevels()

    Timer {
        interval: 80
        repeat: true
        running: control.measuring && control.visible
        onRunningChanged: {
            if (!running) {
                appCore.stopAudioLevels()
                control.levels = [0, 0, 0, 0]
            }
        }
        onTriggered: {
            const now = appCore.takeAudioLevels()
            control.levels = control.levels.map((shown, i) => {
                const level = now[i] || 0
                return level > shown ? level : (shown < 0.01 ? 0 : shown * 0.8 + level * 0.2)
            })
        }
    }

    HoverHandler {
        id: buttonHover
        cursorShape: Qt.PointingHandCursor
        onHoveredChanged: hovered ? openTimer.restart() : openTimer.stop()
    }

    Timer {
        id: openTimer
        interval: 120
        onTriggered: panel.open()
    }

    // Leaves time to cross the gap between the button and the panel.
    Timer {
        id: closeTimer
        interval: 250
        onTriggered: panel.close()
    }

    contentItem: Item {
        Row {
            id: content
            anchors.centerIn: parent
            spacing: 10

            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 3

                Repeater {
                    model: control.rows

                    Rectangle {
                        id: bar
                        required property var modelData
                        readonly property bool on: control.trackOn(bar.modelData.track)

                        width: 4
                        height: 18
                        radius: 1
                        color: bar.on ? Theme.surfacePressed : Theme.statusDanger
                        opacity: bar.on ? 1 : 0.7

                        Rectangle {
                            visible: bar.on
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: Math.round(parent.height * (control.levels[bar.modelData.track] || 0))
                            radius: 1
                            color: Theme.ink
                        }
                    }
                }
            }

            Text {
                visible: !control.compact
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Sesler")
                font.family: Theme.fontSans
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: Theme.ink
            }
        }
    }

    background: Rectangle {
        radius: Theme.pillRadius
        color: control.down ? Theme.glassPressed : (control.hovered || panel.visible ? Theme.glassHover : Theme.glass)
    }

    Popup {
        id: panel

        objectName: "soundPanel"
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        onClosed: control.pinned = false
        x: control.width - width
        y: control.height + 6
        width: 340
        padding: 6
        margins: 8

        background: Rectangle {
            radius: 5
            color: Theme.surfaceCard
            border.width: 1
            border.color: Theme.hairlineStrong
        }

        contentItem: Column {
            HoverHandler {
                id: panelHover
            }

            Repeater {
                model: control.rows

                Item {
                    id: row

                    required property var modelData
                    readonly property int track: row.modelData.track
                    readonly property bool on: control.trackOn(row.track)
                    // Programs are sorted into tracks only while no fixed source is chosen.
                    readonly property bool sorted: !configManager.audioTracks[row.track].sourceId
                    readonly property int bars: 40
                    readonly property int lit: Math.round((control.levels[row.track] || 0) * row.bars)

                    width: parent.width
                    height: 58

                    Text {
                        id: name
                        textFormat: Text.PlainText
                        x: 12
                        y: 10
                        text: row.modelData.label
                        font.family: Theme.fontSans
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        color: row.on ? Theme.ink : Theme.faint
                    }

                    Text {
                        textFormat: Text.PlainText
                        visible: !row.on || row.sorted || row.modelData.role === "mic"
                        anchors.left: name.right
                        anchors.leftMargin: 9
                        anchors.right: toggle.left
                        anchors.rightMargin: 12
                        anchors.baseline: name.baseline
                        text: row.on ? row.modelData.hint : qsTr("Kaydedilmiyor")
                        font.family: Theme.fontSans
                        font.pixelSize: 13
                        color: row.on ? Theme.faint : Theme.statusDanger
                        elide: Text.ElideRight
                    }

                    Row {
                        id: meter
                        x: 12
                        y: 37
                        width: toggle.x - 24
                        spacing: 2

                        Repeater {
                            model: row.bars

                            Rectangle {
                                required property int index
                                width: (meter.width - (row.bars - 1) * 2) / row.bars
                                height: 8
                                radius: 1
                                color: index < row.lit && row.on ? Theme.body : Theme.surfaceHover
                            }
                        }
                    }

                    ToggleSwitch {
                        id: toggle
                        objectName: "soundToggle_" + row.modelData.role
                        anchors.right: parent.right
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        checked: row.on
                        onToggled: function(value) { appCore.setAudioTrackEnabled(row.track, value) }
                    }
                }
            }
        }
    }

    Connections {
        target: panelHover
        function onHoveredChanged() { control.followPointer() }
    }
    Connections {
        target: buttonHover
        function onHoveredChanged() { control.followPointer() }
    }

    function followPointer() {
        if (control.pinned || buttonHover.hovered || panelHover.hovered)
            closeTimer.stop()
        else
            closeTimer.restart()
    }
}
