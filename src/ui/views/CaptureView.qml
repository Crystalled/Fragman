pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ClipStudio.UI

Flickable {
    id: view

    property int cardRadius: 8
    property int controlRadius: 8
    property int contentPadding: 24
    property int rowMinHeight: 58

    readonly property var replayModeOptions: [
        { value: "manual", label: qsTr("Manuel") },
        { value: "auto_game", label: qsTr("Oyun Açıkken") },
        { value: "always", label: qsTr("Sürekli") }
    ]

    readonly property var captureMethodOptions: [
        { value: "monitor_auto", label: Qt.platform.os === "windows" ? qsTr("Ekran (DXGI)") : qsTr("Ekran (PipeWire)") },
        { value: "window_wgc", label: Qt.platform.os === "windows" ? qsTr("Pencere (WGC)") : qsTr("Pencere (PipeWire)") },
        { value: "game_capture", label: qsTr("Oyun") }
    ]

    readonly property var fpsOptions: [
        { value: 30, label: "30 FPS" },
        { value: 60, label: "60 FPS" },
        { value: 120, label: "120 FPS" }
    ]

    readonly property var outputResolutionOptions: [
        { value: "native", label: qsTr("Orijinal") },
        { value: "1080p", label: "1080p" },
        { value: "720p", label: "720p" }
    ]

    readonly property var targetClipSizeOptions: [
        { value: 0, label: qsTr("Kapalı") },
        { value: 10, label: "10 MB" },
        { value: 20, label: "20 MB" },
        { value: 50, label: "50 MB" }
    ]

    readonly property var durationOptions: [
        { value: 30, label: qsTr("30 sn") },
        { value: 45, label: qsTr("45 sn") },
        { value: 60, label: qsTr("60 sn") }
    ]

    readonly property var ramOptions: [
        { value: 512, label: "512 MB" },
        { value: 1024, label: "1 GB" },
        { value: 2048, label: "2 GB" }
    ]

    readonly property var screenshotFormatOptions: [
        { value: "png", label: "PNG" },
        { value: "webp", label: "WebP" },
        { value: "jpg", label: "JPG" }
    ]

    readonly property var screenshotQualityOptions: [
        { value: 80, label: qsTr("%%1").arg(80) },
        { value: 92, label: qsTr("%%1").arg(92) },
        { value: 100, label: qsTr("%%1").arg(100) }
    ]

    readonly property var encoderOptions: {
        var items = []
        if (appCore.hasHardwareEncoder) {
            items.push({
                value: "auto_gpu",
                label: appCore.primaryGpuEncoderLabel.length > 0
                    ? qsTr("GPU (%1)").arg(appCore.primaryGpuEncoderLabel)
                    : qsTr("GPU")
            })
        }
        items.push({ value: "x264", label: qsTr("İşlemci (x264)") })
        return items
    }

    readonly property var codecOptions: {
        var items = []
        var list = appCore.supportedCodecs
        var i = 0
        var code = ""
        for (i = 0; i < list.length; ++i) {
            code = list[i]
            if (code === "h264")
                items.push({ value: "h264", label: "H.264" })
            else if (code === "hevc")
                items.push({ value: "hevc", label: "HEVC" })
            else if (code === "av1")
                items.push({ value: "av1", label: "AV1" })
        }
        return items
    }

    function captureMethodDescription(method) {
        if (Qt.platform.os !== "windows") {
            if (method === "window_wgc")
                return qsTr("Pencere (PipeWire): Yalnızca seçtiğiniz pencereyi PipeWire portalı üzerinden yakalar; masaüstü ve diğer pencereler görünmez.")
            if (method === "game_capture")
                return qsTr("Oyun: Vulkan/OpenGL oyunlarını doğrudan yakalar (vkcapture yüklüyse); bulunamazsa ekran yakalamaya geçer.")
            return qsTr("Ekran (PipeWire): Seçili ekranın tamamını PipeWire portalı üzerinden yakalar. Anti-Cheat sistemleriyle tam uyumludur ve en kararlı seçenektir.")
        }
        if (method === "window_wgc")
            return qsTr("Pencere (WGC): Yalnızca seçtiğiniz pencereyi oyuna müdahale etmeden yakalar; masaüstü ve diğer pencereler görünmez.")
        if (method === "game_capture")
            return qsTr("Oyun: Tam ekran DirectX/Vulkan oyunlarını doğrudan en düşük gecikmeyle yakalar; bazı hile koruma (Anti-Cheat) sistemleri engelleyebilir.")
        return qsTr("Ekran (DXGI): Seçili ekranın tamamını oyuna müdahale etmeden yakalar. Anti-Cheat sistemleriyle tam uyumludur ve en kararlı seçenektir.")
    }

    function trackTitle(role) {
        if (role === "game")
            return qsTr("Oyun Sesi")
        if (role === "chat")
            return qsTr("Sohbet")
        if (role === "mic")
            return qsTr("Mikrofon")
        return qsTr("Sistem")
    }

    function trackDescription(role) {
        if (role === "game")
            return qsTr("Aktif oyunun veya tam ekran uygulamanın sesi.")
        if (role === "chat")
            return qsTr("Discord ve diğer sesli sohbet uygulamalarının sesi.")
        if (role === "mic")
            return qsTr("Seçili mikrofon girişi.")
        return qsTr("Diğer masaüstü ve tarayıcı sesleri.")
    }

    function audioSourceOptionsForRole(role, currentSourceId) {
        var opts = [{ value: "", label: qsTr("Varsayılan") }]
        var sources = appCore.availableAudioSources || []
        var foundCurrent = (currentSourceId === "")
        for (let i = 0; i < sources.length; ++i) {
            let src = sources[i]
            let include = false
            if (role === "mic") {
                include = Boolean(src.isInput)
            } else if (role === "system") {
                include = !Boolean(src.isInput) && !Boolean(src.isProcessLoopback)
            } else {
                include = !Boolean(src.isInput)
            }
            if (!include)
                continue
            let labelText = Boolean(src.isProcessLoopback)
                ? (qsTr("[Uygulama] ") + src.name)
                : src.name
            if (src.id === currentSourceId)
                foundCurrent = true
            opts.push({ value: src.id, label: labelText })
        }
        if (currentSourceId && currentSourceId.length > 0 && !foundCurrent) {
            opts.push({ value: currentSourceId, label: qsTr("Kayıtlı kaynak") })
        }
        return opts
    }

    function sourceIndexFor(opts, currentSourceId) {
        if (!opts || opts.length === 0)
            return 0
        for (let i = 0; i < opts.length; ++i) {
            if (opts[i].value === currentSourceId)
                return i
        }
        return 0
    }

    function monitorOptions() {
        var opts = []
        var list = appCore.availableMonitors || []
        for (let i = 0; i < list.length; ++i) {
            let m = list[i]
            let prefix = Boolean(m.primary) ? qsTr("Birincil · ") : ""
            opts.push({
                value: m.index,
                label: prefix + m.name + " (" + m.width + "×" + m.height + ")"
            })
        }
        return opts
    }

    function monitorIndexFor(opts, currentIdx) {
        if (!opts || opts.length === 0)
            return 0
        for (let i = 0; i < opts.length; ++i) {
            if (opts[i].value === currentIdx)
                return i
        }
        return 0
    }

    function formatGainDb(gainDb) {
        var val = Math.round(gainDb)
        return (val >= 0 ? "+" : "") + val + " dB"
    }

    component ActionBtn: Button {
        id: actBtn

        implicitHeight: 32
        leftPadding: 14
        rightPadding: 14

        HoverHandler {
            cursorShape: actBtn.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        contentItem: Text {
            text: actBtn.text
            font.family: Theme.fontSans
            font.pixelSize: 12
            font.weight: Font.Bold
            color: actBtn.enabled ? Theme.ink : Theme.faint
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            radius: Theme.pillRadius
            color: actBtn.down
                ? Theme.surfacePressed
                : (actBtn.hovered ? Theme.surfaceRaised : Theme.surfaceHover)

            Behavior on color {
                ColorAnimation { duration: Theme.animFast }
            }
        }
    }

    clip: true
    interactive: false
    boundsBehavior: Flickable.StopAtBounds
    flickableDirection: Flickable.VerticalFlick
    pixelAligned: true
    maximumFlickVelocity: 4500
    flickDeceleration: 3200
    contentWidth: width
    contentHeight: contentColumn.y + contentColumn.implicitHeight + view.contentPadding
    ScrollBar.vertical: DarkScrollBar {}

    SmoothWheelHandler {
        flickable: view
        pixelsPerNotch: 150
    }

    component SectionCard: Rectangle {
        id: secCard

        default property alias cardBody: innerCol.data
        property string titleText: ""
        property string subtitleText: ""
        property string badgeText: ""

        Layout.fillWidth: true
        implicitHeight: outerCol.implicitHeight
        radius: view.cardRadius
        color: Theme.surfaceCard

        ColumnLayout {
            id: outerCol
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: 0

            Item {
                Layout.fillWidth: true
                implicitHeight: secCard.subtitleText.length > 0 ? 64 : 46

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 18
                    anchors.rightMargin: 18
                    anchors.topMargin: 12
                    anchors.bottomMargin: 10
                    spacing: 12

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        Text {
                            text: secCard.titleText
                            font.family: Theme.fontSans
                            font.pixelSize: 16
                            font.weight: Font.Bold
                            color: Theme.ink
                        }

                        Text {
                            visible: secCard.subtitleText.length > 0
                            Layout.fillWidth: true
                            text: secCard.subtitleText
                            font.family: Theme.fontSans
                            font.pixelSize: 12
                            color: Theme.mute
                            elide: Text.ElideRight
                        }
                    }

                    Rectangle {
                        visible: secCard.badgeText.length > 0
                        Layout.alignment: Qt.AlignVCenter
                        implicitHeight: 24
                        implicitWidth: secBadgeTxt.implicitWidth + 16
                        radius: Theme.pillRadius
                        color: Theme.surfaceElevated
                        border.width: Theme.borderWidth
                        border.color: Theme.hairline

                        Text {
                            id: secBadgeTxt
                            anchors.centerIn: parent
                            text: secCard.badgeText
                            font: appCore.monoFont(11, false, 0.0, false)
                            color: Theme.mute
                        }
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: Theme.borderWidth
                    color: Theme.hairline
                }
            }

            ColumnLayout {
                id: innerCol
                Layout.fillWidth: true
                spacing: 0
            }
        }
    }

    component SettingRow: Item {
        id: setRow

        default property alias trailingControl: rightSlot.data
        property string titleText: ""
        property string descriptionText: ""

        Layout.fillWidth: true
        implicitHeight: Math.max(view.rowMinHeight, Math.max(textCol.implicitHeight, rightSlot.implicitHeight) + 24)

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            spacing: 16

            ColumnLayout {
                id: textCol
                Layout.fillWidth: true
                spacing: 3

                Text {
                    Layout.fillWidth: true
                    text: setRow.titleText
                    wrapMode: Text.WordWrap
                    font.family: Theme.fontSans
                    font.pixelSize: 14
                    font.weight: Font.Bold
                    color: Theme.ink
                }

                Text {
                    Layout.fillWidth: true
                    text: setRow.descriptionText
                    font.family: Theme.fontSans
                    font.pixelSize: 12
                    color: Theme.mute
                    wrapMode: Text.WordWrap
                }
            }

            RowLayout {
                id: rightSlot
                Layout.alignment: Qt.AlignVCenter
                spacing: 8
            }
        }
    }

    component RowDivider: Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: Theme.borderWidth
        color: Theme.hairline
    }

    ColumnLayout {
        id: contentColumn
        width: Math.max(320, Math.min(parent.width - (view.contentPadding * 2), 880))
        x: Math.max(view.contentPadding, Math.round((parent.width - width) / 2))
        y: 20
        spacing: 18

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4

            Text {
                text: qsTr("Yakalama ve Ses")
                font: appCore.displayFont(28, -0.3)
                color: Theme.ink
            }

            Text {
                text: qsTr("Anlık tekrar belleği, video kodlayıcı, performans ve çoklu ses kanalı ayarları.")
                font.family: Theme.fontSans
                font.pixelSize: 13
                color: Theme.mute
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }

        Rectangle {
            visible: !appCore.backendAvailable
            Layout.fillWidth: true
            implicitHeight: noticeCol.implicitHeight + 28
            radius: view.cardRadius
            color: Theme.surfaceCard

            ColumnLayout {
                id: noticeCol
                anchors.fill: parent
                anchors.margins: 16
                spacing: 4

                Text {
                    text: qsTr("Yakalama bileşenleri bulunamadı")
                    font.family: Theme.fontSans
                    font.pixelSize: 14
                    font.weight: Font.Bold
                    color: Theme.ink
                }

                Text {
                    Layout.fillWidth: true
                    text: qsTr("Kayıt ve anlık tekrar için gerekli yakalama dosyalarını uygulama klasörüne ekleyin. Yaptığınız ayarlar yine de kaydedilir.")
                    font.family: Theme.fontSans
                    font.pixelSize: 12
                    color: Theme.mute
                    wrapMode: Text.WordWrap
                }
            }
        }

        SectionCard {
            titleText: qsTr("Anlık Tekrar")
            subtitleText: qsTr("Beklerken diske yazmaz; son anları yalnızca belirlenen RAM sınırında tutar.")

            SettingRow {
                visible: appCore.backendAvailable
                titleText: qsTr("Anlık Tekrarı Aç")
                descriptionText: qsTr("Son anları arka planda bellekte tutar; %1 tuşuna basınca klibi kaydeder.").arg(appCore.saveReplayShortcut)

                ToggleSwitch {
                    checked: appCore.replayArmed
                    onToggled: function() {
                        appCore.toggleReplayArm()
                    }
                }
            }

            RowDivider {
                visible: appCore.backendAvailable
            }

            SettingRow {
                titleText: qsTr("Başlatma Modu")
                descriptionText: qsTr("Anlık tekrarın elle mi, oyun açılınca mı yoksa sürekli mi çalışacağını seçin.")

                SegmentedControl {
                    controlRadius: view.controlRadius
                    options: view.replayModeOptions
                    currentValue: configManager.replayMode
                    onSelected: function(val) {
                        appCore.setReplayMode(val)
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("Klip Süresi")
                descriptionText: qsTr("Kısayola basıldığında geriye dönük kaydedilecek süre (5–600 sn).")

                SegmentedControl {
                    controlRadius: view.controlRadius
                    horizontalPad: 16
                    options: view.durationOptions
                    currentValue: configManager.replayDurationSec
                    onSelected: function(val) {
                        appCore.setReplayDurationSec(val)
                    }
                }

                SpinBox {
                    id: customDurationSpin

                    from: 5
                    to: 600
                    stepSize: 5
                    editable: true
                    implicitWidth: 104
                    implicitHeight: 32
                    value: configManager.replayDurationSec
                    textFromValue: function(val) { return val + " " + qsTr("sn") }
                    valueFromText: function(txt) {
                        var n = parseInt(String(txt), 10)
                        return isNaN(n) ? customDurationSpin.value : Math.max(5, Math.min(600, n))
                    }
                    onValueModified: appCore.setReplayDurationSec(value)

                    contentItem: TextInput {
                        text: customDurationSpin.displayText
                        font: appCore.monoFont(12, false, 0.0, true)
                        color: Theme.ink
                        horizontalAlignment: Qt.AlignHCenter
                        verticalAlignment: Qt.AlignVCenter
                        readOnly: !customDurationSpin.editable
                        validator: customDurationSpin.validator
                        inputMethodHints: Qt.ImhDigitsOnly
                        selectByMouse: true
                    }

                    up.indicator: Rectangle {
                        x: customDurationSpin.width - width
                        height: customDurationSpin.height
                        width: 24
                        radius: Theme.pillRadius
                        color: customDurationSpin.up.pressed ? Theme.surfacePressed : Theme.surfaceHover
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        Text {
                            anchors.centerIn: parent
                            text: "+"
                            font: appCore.monoFont(13, false, 0.0, true)
                            color: Theme.ink
                        }
                    }

                    down.indicator: Rectangle {
                        x: 0
                        height: customDurationSpin.height
                        width: 24
                        radius: Theme.pillRadius
                        color: customDurationSpin.down.pressed ? Theme.surfacePressed : Theme.surfaceHover
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        Text {
                            anchors.centerIn: parent
                            text: "-"
                            font: appCore.monoFont(13, false, 0.0, true)
                            color: Theme.ink
                        }
                    }

                    background: Rectangle {
                        radius: Theme.pillRadius
                        color: Theme.surfaceElevated
                        border.width: Theme.borderWidth
                        border.color: customDurationSpin.activeFocus ? Theme.primary : Theme.hairlineStrong
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("Bellek Sınırı")
                descriptionText: qsTr("Anlık tekrar için ayrılabilecek en fazla sistem belleği (RAM).")

                SegmentedControl {
                    controlRadius: view.controlRadius
                    options: view.ramOptions
                    currentValue: configManager.replayMaxRamMb
                    onSelected: function(val) {
                        appCore.setReplayMaxRamMb(val)
                    }
                }
            }
        }

        SectionCard {
            titleText: qsTr("Görüntü ve Kodlama")
            subtitleText: qsTr("Kayıt kalitesi, çözünürlük ve donanım performansı ayarları.")
            badgeText: appCore.activeEncoderSummary

            SettingRow {
                titleText: qsTr("Yakalama Yöntemi")
                descriptionText: view.captureMethodDescription(configManager.captureMethod)

                SegmentedControl {
                    controlRadius: view.controlRadius
                    options: view.captureMethodOptions
                    currentValue: configManager.captureMethod
                    onSelected: function(val) {
                        appCore.setCaptureMethod(val)
                    }
                }
            }

            RowDivider {
                visible: configManager.captureMethod === "monitor_auto" && appCore.availableMonitors.length > 0
            }

            SettingRow {
                visible: configManager.captureMethod === "monitor_auto" && appCore.availableMonitors.length > 0
                titleText: qsTr("Hedef Monitör")
                descriptionText: qsTr("Ekran yakalama modunda kaydedilecek monitörü seçin.")

                DarkComboBox {
                    id: monitorCombo

                    readonly property var monOpts: view.monitorOptions()

                    implicitWidth: 260
                    implicitHeight: 32
                    popupRadius: view.cardRadius
                    maxPopupHeight: 200
                    model: monitorCombo.monOpts
                    textRole: "label"
                    currentIndex: view.monitorIndexFor(monitorCombo.monOpts, configManager.monitorIndex)

                    onActivated: function(idx) {
                        if (idx >= 0 && idx < monitorCombo.monOpts.length) {
                            appCore.setMonitorIndex(monitorCombo.monOpts[idx].value)
                        }
                    }
                }
            }

            RowDivider {}

            Item {
                Layout.fillWidth: true
                implicitHeight: recRow.implicitHeight + 44

                Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 18
                    anchors.rightMargin: 18
                    anchors.topMargin: 10
                    anchors.bottomMargin: 10
                    radius: view.controlRadius
                    color: Qt.rgba(0.118, 0.843, 0.376, 0.08)
                    border.width: Theme.borderWidth
                    border.color: Qt.rgba(0.118, 0.843, 0.376, 0.28)
                }

                RowLayout {
                    id: recRow
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 32
                    anchors.rightMargin: 32
                    spacing: 14

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        RowLayout {
                            spacing: 8

                            Text {
                                text: qsTr("Donanımınıza Önerilen:")
                                font.family: Theme.fontSans
                                font.pixelSize: 12
                                font.weight: Font.Bold
                                color: Theme.ink
                            }

                            Text {
                                text: appCore.recommendedEncodingLabel
                                font: appCore.monoFont(12, false, 0.0, true)
                                color: Theme.primary
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            text: appCore.detectedHardwareSummary
                            font.family: Theme.fontSans
                            font.pixelSize: 11
                            color: Theme.mute
                            elide: Text.ElideRight
                        }

                        Text {
                            Layout.fillWidth: true
                            text: appCore.recommendedEncodingReason
                            font.family: Theme.fontSans
                            font.pixelSize: 11
                            color: Theme.faint
                            wrapMode: Text.WordWrap
                        }
                    }

                    ActionBtn {
                        visible: !appCore.isUsingRecommendedEncoding
                        text: qsTr("Önerileni Uygula")
                        onClicked: appCore.applyRecommendedEncoding()
                    }

                    Rectangle {
                        visible: appCore.isUsingRecommendedEncoding
                        Layout.alignment: Qt.AlignVCenter
                        implicitHeight: 26
                        implicitWidth: optimalTxt.implicitWidth + 18
                        radius: Theme.pillRadius
                        color: Qt.rgba(0.118, 0.843, 0.376, 0.16)
                        border.width: Theme.borderWidth
                        border.color: Qt.rgba(0.118, 0.843, 0.376, 0.42)

                        Text {
                            id: optimalTxt
                            anchors.centerIn: parent
                            text: qsTr("Önerilen Etkin")
                            font.family: Theme.fontSans
                            font.pixelSize: 11
                            font.weight: Font.Bold
                            color: Theme.primary
                        }
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("Kodlayıcı")
                descriptionText: qsTr("Video kaydının ekran kartıyla mı yoksa işlemciyle mi yapılacağını seçin.")

                SegmentedControl {
                    controlRadius: view.controlRadius
                    options: view.encoderOptions
                    currentValue: appCore.hasHardwareEncoder ? configManager.encoderPreference : "x264"
                    onSelected: function(val) {
                        appCore.setEncoderPreference(val)
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("Video Kodeği")
                descriptionText: qsTr("Videoların kaydedileceği sıkıştırma standardı.")

                SegmentedControl {
                    controlRadius: view.controlRadius
                    options: view.codecOptions
                    currentValue: configManager.videoCodec
                    onSelected: function(val) {
                        appCore.setVideoCodec(val)
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("Kare Hızı")
                descriptionText: qsTr("Video kaydı ve anlık tekrar için saniyedeki kare sayısı.")

                SegmentedControl {
                    controlRadius: view.controlRadius
                    options: view.fpsOptions
                    currentValue: configManager.captureFps
                    onSelected: function(val) {
                        appCore.setCaptureFps(val)
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("Çıkış Çözünürlüğü")
                descriptionText: configManager.outputResolution === "native"
                    ? qsTr("Klipleri ekranınızın kendi çözünürlüğünde kaydeder; daha küçük dosya için 1080p veya 720p seçebilirsiniz.")
                    : qsTr("Klipler doğrudan %1 olarak kaydedilir; sonradan küçültme gerekmez.").arg(configManager.outputResolution)

                SegmentedControl {
                    controlRadius: view.controlRadius
                    options: view.outputResolutionOptions
                    currentValue: configManager.outputResolution
                    onSelected: function(val) {
                        appCore.setOutputResolution(val)
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("Hedef Klip Boyutu")
                descriptionText: configManager.targetClipSizeMb > 0
                    ? qsTr("Anlık tekrar klipleri doğrudan %1 MB altında kaydedilir (%2 sn için otomatik bitrate).").arg(configManager.targetClipSizeMb).arg(configManager.replayDurationSec)
                    : qsTr("Kapalıyken akıllı kalite (CQP) kullanılır; 10/20/50 MB seçerseniz klipler paylaşmaya hazır boyutta kaydedilir.")

                SegmentedControl {
                    controlRadius: view.controlRadius
                    options: view.targetClipSizeOptions
                    currentValue: configManager.targetClipSizeMb
                    onSelected: function(val) {
                        appCore.setTargetClipSizeMb(val)
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("HDR Yakalama")
                descriptionText: qsTr("HDR destekli ekranlarda renkleri ve parlaklığı doğru yakalar.")

                ToggleSwitch {
                    checked: configManager.hdrEnabled
                    onToggled: function(val) {
                        appCore.setHdrEnabled(val)
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("Oyun Performans Modu")
                descriptionText: qsTr("Oyun FPS'ini korumak için yakalamanın ekran kartı kullanımını en aza indirir.")

                ToggleSwitch {
                    checked: configManager.lowVramOptimization
                    onToggled: function(val) {
                        appCore.setLowVramOptimization(val)
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("Oyun İçi GPU Çözme Koruması")
                descriptionText: qsTr("Oyun açıkken editör oynatımını işlemciye alarak ekran kartı belleğini korur.")

                ToggleSwitch {
                    checked: configManager.disableHwDecodeDuringGame
                    onToggled: function(val) {
                        appCore.setDisableHwDecodeDuringGame(val)
                    }
                }
            }
        }

        SectionCard {
            titleText: qsTr("Ses Kanalları")
            subtitleText: qsTr("Açık kanallar videoya ayrı ses izleri olarak kaydedilir; editörde her birini ayrı ayarlayabilirsiniz.")

            SettingRow {
                titleText: qsTr("Ses Cihazları ve Uygulamalar")
                descriptionText: qsTr("Her kanal için bir ses cihazı veya çalışan uygulama seçebilirsiniz.")

                ActionBtn {
                    text: qsTr("Kaynakları Yenile")
                    onClicked: appCore.refreshAudioSources()
                }
            }

            Repeater {
                model: configManager.audioTracks

                delegate: ColumnLayout {
                    id: trackDelegate

                    required property var modelData
                    required property int index

                    Layout.fillWidth: true
                    spacing: 0

                    RowDivider {}

                    SettingRow {
                        titleText: view.trackTitle(trackDelegate.modelData.role)
                        descriptionText: view.trackDescription(trackDelegate.modelData.role)

                        ToggleSwitch {
                            checked: trackDelegate.modelData.enabled
                            onToggled: function(val) {
                                appCore.setAudioTrackEnabled(trackDelegate.modelData.index, val)
                            }
                        }
                    }

                    Item {
                        visible: trackDelegate.modelData.enabled
                        Layout.fillWidth: true
                        implicitHeight: trackControlsRow.implicitHeight + 14

                        RowLayout {
                            id: trackControlsRow
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.leftMargin: 18
                            anchors.rightMargin: 18
                            spacing: 12

                            DarkComboBox {
                                id: sourceCombo

                                readonly property var sourceOptions: view.audioSourceOptionsForRole(
                                    trackDelegate.modelData.role,
                                    trackDelegate.modelData.sourceId || "")

                                Layout.fillWidth: true
                                Layout.minimumWidth: 200
                                implicitHeight: 32
                                popupRadius: view.cardRadius
                                model: sourceCombo.sourceOptions
                                textRole: "label"
                                currentIndex: view.sourceIndexFor(
                                    sourceCombo.sourceOptions,
                                    trackDelegate.modelData.sourceId || "")

                                onActivated: function(idx) {
                                    if (idx >= 0 && idx < sourceCombo.sourceOptions.length) {
                                        appCore.setAudioTrackSourceId(
                                            trackDelegate.modelData.index,
                                            sourceCombo.sourceOptions[idx].value)
                                    }
                                }
                            }

                            DarkSlider {
                                id: gainSlider

                                Layout.preferredWidth: 136
                                from: -24
                                to: 12
                                stepSize: 1
                                notchPosition: 24.0 / 36.0

                                Binding {
                                    target: gainSlider
                                    property: "value"
                                    value: trackDelegate.modelData.gainDb
                                    when: !gainSlider.pressed
                                    restoreMode: Binding.RestoreNone
                                }

                                onPressedChanged: {
                                    if (!pressed) {
                                        appCore.setAudioTrackGainDb(trackDelegate.modelData.index, Math.round(value))
                                    }
                                }
                                onMoved: {
                                    if (!pressed) {
                                        appCore.setAudioTrackGainDb(trackDelegate.modelData.index, Math.round(value))
                                    }
                                }
                            }

                            Rectangle {
                                id: gainResetPill
                                implicitHeight: 26
                                implicitWidth: Math.max(60, gainText.implicitWidth + 16)
                                radius: Theme.pillRadius
                                color: gainResetMouse.containsMouse ? Theme.surfaceRaised : Theme.surfaceHover

                                DarkToolTip {
                                    targetHovered: gainResetMouse.containsMouse
                                    preferAbove: true
                                    text: qsTr("0 dB'ye sıfırla")
                                }

                                Text {
                                    id: gainText
                                    anchors.centerIn: parent
                                    text: view.formatGainDb(gainSlider.value)
                                    font: appCore.monoFont(11, false, 0.0, true)
                                    color: Math.round(gainSlider.value) === 0 ? Theme.mute : Theme.primary
                                }

                                MouseArea {
                                    id: gainResetMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: appCore.setAudioTrackGainDb(trackDelegate.modelData.index, 0)
                                }
                            }
                        }
                    }
                }
            }
        }

        SectionCard {
            titleText: qsTr("Ekran Görüntüsü")
            subtitleText: qsTr("Ekran görüntülerinin dosya biçimi ve pano ayarları.")

            SettingRow {
                titleText: qsTr("Dosya Biçimi")
                descriptionText: qsTr("Ekran görüntülerinin kaydedileceği dosya türü.")

                SegmentedControl {
                    controlRadius: view.controlRadius
                    options: view.screenshotFormatOptions
                    currentValue: configManager.screenshotFormat
                    onSelected: function(val) {
                        appCore.setScreenshotFormat(val)
                    }
                }
            }

            RowDivider {
                visible: configManager.screenshotFormat !== "png"
            }

            SettingRow {
                visible: configManager.screenshotFormat !== "png"
                titleText: qsTr("Sıkıştırma Kalitesi")
                descriptionText: qsTr("WebP ve JPG dosyaları için görüntü kalitesi.")

                SegmentedControl {
                    controlRadius: view.controlRadius
                    options: view.screenshotQualityOptions
                    currentValue: configManager.screenshotQuality
                    onSelected: function(val) {
                        appCore.setScreenshotQuality(val)
                    }
                }
            }

            RowDivider {}

            SettingRow {
                titleText: qsTr("Panoya Otomatik Kopyala")
                descriptionText: qsTr("Alınan ekran görüntüsünü hemen panoya kopyalar.")

                ToggleSwitch {
                    checked: configManager.screenshotAutoCopy
                    onToggled: function(val) {
                        appCore.setScreenshotAutoCopy(val)
                    }
                }
            }
        }
    }
}
