pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Fragman.UI

Item {
    id: view

    property int cardRadius: 4
    property int controlRadius: 4
    property int contentPadding: 28
    property int rowMinHeight: 74
    property string category: "replay"

    readonly property var categories: [
        { value: "replay", label: qsTr("Anlık tekrar") },
        { value: "video", label: qsTr("Görüntü") },
        { value: "audio", label: qsTr("Ses") },
        { value: "keys", label: qsTr("Kısayollar") },
        { value: "osd", label: qsTr("Bildirimler") },
        { value: "storage", label: qsTr("Depolama") },
        { value: "look", label: qsTr("Görünüm") },
        { value: "app", label: qsTr("Uygulama") }
    ]

    function labelOf(options, value) {
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === value)
                return options[i].label
        }
        return String(value)
    }

    readonly property var facts: {
        switch (view.category) {
        case "replay":
            return [
                { value: qsTr("%1 sn").arg(configManager.replayDurationSec), label: qsTr("Klip süresi") },
                { value: view.labelOf(view.ramOptions, configManager.replayMaxRamMb), label: qsTr("Bellek sınırı") },
                { value: appCore.replayArmed ? qsTr("Açık") : qsTr("Kapalı"), label: qsTr("Durum") }
            ]
        case "video":
            return [
                { value: view.labelOf(view.outputResolutionOptions, configManager.outputResolution), label: qsTr("Çözünürlük") },
                { value: String(configManager.captureFps), label: qsTr("Kare hızı") },
                { value: view.labelOf(view.codecOptions, configManager.videoCodec).toUpperCase(), label: qsTr("Codec") }
            ]
        case "audio": {
            let active = 0
            for (let i = 0; i < configManager.audioTracks.length; ++i)
                active += configManager.audioTracks[i].enabled ? 1 : 0
            return [{ value: String(active), label: qsTr("Açık kanal") }]
        }
        case "keys":
            return [{ value: view.keyLabel(appCore.saveReplayShortcut) || qsTr("Yok"), label: qsTr("Klibi kaydet") }]
        case "osd":
            return [
                { value: configManager.osdEnabled ? qsTr("Açık") : qsTr("Kapalı"), label: qsTr("Köşe bildirimi") },
                { value: qsTr("%1 sn").arg(configManager.osdDurationMs / 1000), label: qsTr("Süre") }
            ]
        case "storage":
            return [
                { value: libraryModel.formattedTotalSize, label: qsTr("%1 öğe").arg(libraryModel.totalCount) },
                { value: appCore.captureDriveFreeText, label: qsTr("Boş alan") }
            ]
        case "look":
            return [{ value: view.labelOf(view.languageOptions, appCore.currentLanguage), label: qsTr("Arayüz dili") }]
        default:
            return [{ value: updater.currentVersion, label: qsTr("Sürüm") }]
        }
    }

    readonly property bool narrow: view.width < 1000

    readonly property string clipSizeText: {
        if (configManager.targetClipSizeMb > 0)
            return configManager.targetClipSizeMb + " MB"
        const rate = clipModel.count >= 0 ? clipModel.recentBytesPerSecond() : 0
        return rate > 0 ? Math.round(rate * configManager.replayDurationSec / 1048576) + " MB" : ""
    }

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
        { value: 30, label: "30" },
        { value: 60, label: "60" },
        { value: 120, label: "120" },
        { value: 144, label: "144" }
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
        return qsTr("Tarayıcı, müzik ve diğer masaüstü sesleri.")
    }

    function audioSourceOptionsForRole(role, currentSourceId) {
        var opts = [{
            value: "",
            label: role !== "mic" && Qt.platform.os === "windows" ? qsTr("Otomatik (uygulamaya göre ayır)") : qsTr("Varsayılan")
        }]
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

    readonly property var languageOptions: [
        { value: "en_US", label: "English" },
        { value: "tr_TR", label: "Türkçe" }
    ]

    readonly property var densityOptions: [
        { value: "comfortable", label: qsTr("Rahat") },
        { value: "compact", label: qsTr("Kompakt") }
    ]

    readonly property var radiusOptions: [
        { value: "sharp", label: qsTr("Keskin") },
        { value: "balanced", label: qsTr("Dengeli") },
        { value: "soft", label: qsTr("Yumuşak") }
    ]

    readonly property var osdProgressStyleOptions: [
        { value: "ring", label: qsTr("Simge çevresi") },
        { value: "bar", label: qsTr("Alt Çizgi") }
    ]

    readonly property var osdBlurOptions: [
        { value: "off", label: qsTr("Kapalı") },
        { value: "light", label: qsTr("Hafif") },
        { value: "strong", label: qsTr("Güçlü") }
    ]

    readonly property var osdPositionOptions: [
        { value: "top_right", label: qsTr("Sağ Üst") },
        { value: "top_left", label: qsTr("Sol Üst") },
        { value: "bottom_right", label: qsTr("Sağ Alt") },
        { value: "bottom_left", label: qsTr("Sol Alt") }
    ]

    readonly property var osdSizeOptions: [
        { value: "small", label: qsTr("Küçük") },
        { value: "normal", label: qsTr("Normal") },
        { value: "large", label: qsTr("Büyük") }
    ]

    readonly property var fontOptions: {
        var candidates = Qt.platform.os === "windows"
            ? ["Segoe UI", "Segoe UI Variable", "Inter", "Bahnschrift", "Calibri", "Trebuchet MS", "Consolas", "Cascadia Mono"]
            : ["Inter", "Noto Sans", "DejaVu Sans", "Liberation Sans", "Cantarell", "Adwaita Sans", "JetBrains Mono", "Hack"]
        var installed = Qt.fontFamilies()
        var current = configManager.fontFamily
        var names = candidates.filter(function(name) { return name === current || installed.indexOf(name) >= 0 })
        if (current.length > 0 && names.indexOf(current) < 0)
            names.unshift(current)
        return names.map(function(name) { return { value: name, label: name } })
    }

    function fontIndexFor(family) {
        return Math.max(0, view.fontOptions.findIndex(function(opt) { return opt.value === family }))
    }

    function updateStatusText(state) {
        switch (state) {
        case "checking":
            return qsTr("Güncellemeler denetleniyor…")
        case "downloading":
            return qsTr("Sürüm %1 indiriliyor · %%2").arg(updater.newVersion).arg(updater.progress)
        case "ready":
            return qsTr("Sürüm %1 hazır. Uygulama bir sonraki açılışta güncellenir.").arg(updater.newVersion)
        case "available":
            return qsTr("Sürüm %1 yayınlandı. Elle indirip kurman gerekiyor.").arg(updater.newVersion)
        case "current":
            return qsTr("Uygulama güncel · Sürüm %1").arg(updater.currentVersion)
        case "error":
            return qsTr("Güncellemeler denetlenemedi. Daha sonra yeniden denenecek.")
        default:
            if (!updater.selfUpdating)
                return qsTr("Yeni bir sürüm çıktığında haber verir. Sürüm %1").arg(updater.currentVersion)
            return qsTr("Yeni sürümleri arka planda indirir, bir sonraki açılışta kurar. Sürüm %1").arg(updater.currentVersion)
        }
    }

    function keyLabel(sequence) {
        return Qt.platform.os === "windows" ? sequence : String(sequence).replace(/\bWin\b/g, "Meta")
    }

    readonly property var osdDurationOptions: [
        { value: 1500, label: qsTr("1.5 sn") },
        { value: 2500, label: qsTr("2.5 sn") },
        { value: 4000, label: qsTr("4 sn") },
        { value: 6000, label: qsTr("6 sn") }
    ]

    readonly property var osdSoundOptions: [
        { value: "off", label: qsTr("Kapalı") },
        { value: "chime", label: qsTr("Çan") },
        { value: "drop", label: qsTr("Damla") },
        { value: "tap", label: qsTr("Tık") },
        { value: "file", label: qsTr("Dosya") }
    ]

    function previewFilename(tpl) {
        var s = String(tpl && tpl.length > 0 ? tpl : "{game}_{date}_{time}")
        s = s.replace(/\{game\}/g, "Rust")
             .replace(/\{date\}/g, "2026-12-11")
             .replace(/\{time\}/g, "20-05-00")
        return s + ".mp4"
    }

    function fileNameFromPath(path) {
        var s = ""
        var idx = -1
        if (!path || path.length === 0)
            return ""
        s = String(path).replace(/\\/g, "/")
        idx = s.lastIndexOf("/")
        return idx >= 0 ? s.slice(idx + 1) : s
    }

    function win32VkToken(vk) {
        if ((vk >= 0x41 && vk <= 0x5A) || (vk >= 0x30 && vk <= 0x39))
            return String.fromCharCode(vk)
        if (vk >= 0x70 && vk <= 0x87)
            return "F" + (vk - 0x70 + 1)
        if (vk >= 0x60 && vk <= 0x69)
            return "Num" + (vk - 0x60)

        switch (vk) {
        case 0x2C: return "Print"
        case 0x08: return "Backspace"
        case 0x09: return "Tab"
        case 0x0D: return "Enter"
        case 0x13: return "Pause"
        case 0x14: return "CapsLock"
        case 0x20: return "Space"
        case 0x21: return "PageUp"
        case 0x22: return "PageDown"
        case 0x23: return "End"
        case 0x24: return "Home"
        case 0x25: return "Left"
        case 0x26: return "Up"
        case 0x27: return "Right"
        case 0x28: return "Down"
        case 0x2D: return "Insert"
        case 0x2E: return "Delete"
        case 0x5D: return "Menu"
        case 0x6A: return "NumMul"
        case 0x6B: return "NumAdd"
        case 0x6D: return "NumSub"
        case 0x6E: return "NumDec"
        case 0x6F: return "NumDiv"
        case 0x90: return "NumLock"
        case 0x91: return "ScrollLock"
        case 0xBA: return "Semicolon"
        case 0xBB: return "Equals"
        case 0xBC: return "Comma"
        case 0xBD: return "Minus"
        case 0xBE: return "Period"
        case 0xBF: return "Slash"
        case 0xC0: return "Grave"
        case 0xDB: return "BracketLeft"
        case 0xDC: return "Backslash"
        case 0xDD: return "BracketRight"
        case 0xDE: return "Quote"
        case 0xDF: return "Oem8"
        case 0xE2: return "Oem102"
        default: break
        }

        if (vk >= 0x08 && vk <= 0xFE) {
            let hex = vk.toString(16).toUpperCase()
            return "VK_" + (hex.length < 2 ? "0" + hex : hex)
        }
        return ""
    }

    function buildKeySequence(event) {
        if (event.key === Qt.Key_Control || event.key === Qt.Key_Shift ||
            event.key === Qt.Key_Alt || event.key === Qt.Key_AltGr ||
            event.key === Qt.Key_Meta || event.key === Qt.Key_Super_L ||
            event.key === Qt.Key_Super_R || event.key === Qt.Key_Hyper_L ||
            event.key === Qt.Key_Hyper_R) {
            return ""
        }

        var parts = []
        var keyName = ""
        var isKeypad = (event.modifiers & Qt.KeypadModifier) !== 0
        if (event.modifiers & Qt.ControlModifier)
            parts.push("Ctrl")
        if (event.modifiers & Qt.AltModifier)
            parts.push("Alt")
        if (event.modifiers & Qt.ShiftModifier)
            parts.push("Shift")
        if (event.modifiers & Qt.MetaModifier)
            parts.push("Win")

        if (event.key === Qt.Key_Print || event.key === Qt.Key_SysReq || (Qt.platform.os === "windows" && event.nativeVirtualKey === 0x2C)) {
            keyName = "Print"
        } else if (isKeypad) {
            if (event.key >= Qt.Key_0 && event.key <= Qt.Key_9) {
                keyName = "Num" + (event.key - Qt.Key_0)
            } else if (event.key === Qt.Key_Insert) {
                keyName = "Num0"
            } else if (event.key === Qt.Key_End) {
                keyName = "Num1"
            } else if (event.key === Qt.Key_Down) {
                keyName = "Num2"
            } else if (event.key === Qt.Key_PageDown) {
                keyName = "Num3"
            } else if (event.key === Qt.Key_Left) {
                keyName = "Num4"
            } else if (event.key === Qt.Key_Clear) {
                keyName = "Num5"
            } else if (event.key === Qt.Key_Right) {
                keyName = "Num6"
            } else if (event.key === Qt.Key_Home) {
                keyName = "Num7"
            } else if (event.key === Qt.Key_Up) {
                keyName = "Num8"
            } else if (event.key === Qt.Key_PageUp) {
                keyName = "Num9"
            } else if (event.key === Qt.Key_Plus) {
                keyName = "NumAdd"
            } else if (event.key === Qt.Key_Minus) {
                keyName = "NumSub"
            } else if (event.key === Qt.Key_Asterisk) {
                keyName = "NumMul"
            } else if (event.key === Qt.Key_Slash) {
                keyName = "NumDiv"
            } else if (event.key === Qt.Key_Period || event.key === Qt.Key_Comma || event.key === Qt.Key_Delete) {
                keyName = "NumDec"
            } else if (event.key === Qt.Key_Enter || event.key === Qt.Key_Return) {
                keyName = "Enter"
            }
        }

        if (keyName.length === 0) {
            if (event.key >= Qt.Key_A && event.key <= Qt.Key_Z) {
                keyName = String.fromCharCode(event.key)
            } else if (event.key >= Qt.Key_0 && event.key <= Qt.Key_9) {
                keyName = String.fromCharCode(event.key)
            } else if (event.key >= Qt.Key_F1 && event.key <= Qt.Key_F24) {
                keyName = "F" + (event.key - Qt.Key_F1 + 1)
            } else if (event.key === Qt.Key_Space) {
                keyName = "Space"
            } else if (event.key === Qt.Key_Tab) {
                keyName = "Tab"
            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                keyName = "Enter"
            } else if (event.key === Qt.Key_Backspace) {
                keyName = "Backspace"
            } else if (event.key === Qt.Key_Insert) {
                keyName = "Insert"
            } else if (event.key === Qt.Key_Delete) {
                keyName = "Delete"
            } else if (event.key === Qt.Key_Home) {
                keyName = "Home"
            } else if (event.key === Qt.Key_End) {
                keyName = "End"
            } else if (event.key === Qt.Key_PageUp) {
                keyName = "PageUp"
            } else if (event.key === Qt.Key_PageDown) {
                keyName = "PageDown"
            } else if (event.key === Qt.Key_Left) {
                keyName = "Left"
            } else if (event.key === Qt.Key_Up) {
                keyName = "Up"
            } else if (event.key === Qt.Key_Right) {
                keyName = "Right"
            } else if (event.key === Qt.Key_Down) {
                keyName = "Down"
            } else if (event.key === Qt.Key_Pause) {
                keyName = "Pause"
            } else if (event.key === Qt.Key_CapsLock) {
                keyName = "CapsLock"
            } else if (event.key === Qt.Key_ScrollLock) {
                keyName = "ScrollLock"
            } else if (event.key === Qt.Key_NumLock) {
                keyName = "NumLock"
            } else if (event.key === Qt.Key_Menu) {
                keyName = "Menu"
            } else if (event.key === Qt.Key_Semicolon) {
                keyName = "Semicolon"
            } else if (event.key === Qt.Key_Equal || event.key === Qt.Key_Plus) {
                keyName = "Equals"
            } else if (event.key === Qt.Key_Comma) {
                keyName = "Comma"
            } else if (event.key === Qt.Key_Minus) {
                keyName = "Minus"
            } else if (event.key === Qt.Key_Period) {
                keyName = "Period"
            } else if (event.key === Qt.Key_Slash) {
                keyName = "Slash"
            } else if (event.key === Qt.Key_QuoteLeft) {
                keyName = "Grave"
            } else if (event.key === Qt.Key_BracketLeft) {
                keyName = "BracketLeft"
            } else if (event.key === Qt.Key_Backslash) {
                keyName = "Backslash"
            } else if (event.key === Qt.Key_BracketRight) {
                keyName = "BracketRight"
            } else if (event.key === Qt.Key_Apostrophe) {
                keyName = "Quote"
            } else if (event.key === Qt.Key_Less) {
                keyName = "Oem102"
            } else if (Qt.platform.os === "windows" && event.nativeVirtualKey && event.nativeVirtualKey > 0) {
                keyName = view.win32VkToken(event.nativeVirtualKey)
            }
        }

        if (keyName.length === 0)
            return ""
        parts.push(keyName)
        return parts.join("+")
    }

    function buildMouseSequence(button, modifiers) {
        var parts = []
        if (modifiers & Qt.ControlModifier)
            parts.push("Ctrl")
        if (modifiers & Qt.AltModifier)
            parts.push("Alt")
        if (modifiers & Qt.ShiftModifier)
            parts.push("Shift")
        if (modifiers & Qt.MetaModifier)
            parts.push("Win")

        if (button === Qt.MiddleButton)
            parts.push("Mouse3")
        else if (button === Qt.BackButton)
            parts.push("Mouse4")
        else if (button === Qt.ForwardButton)
            parts.push("Mouse5")
        else
            return ""

        return parts.join("+")
    }

    Component.onDestruction: {
        if (appCore && appCore.hotkeyCaptureActive) {
            appCore.cancelHotkeyCapture()
        }
    }

    Item {
        id: hotkeyCaptureSink
        width: 0
        height: 0
        focus: appCore.hotkeyCaptureActive

        Keys.onPressed: function(event) {
            var seq = ""
            if (!appCore.hotkeyCaptureActive)
                return
            event.accepted = true
            if (event.key === Qt.Key_Escape && (event.modifiers & ~Qt.KeypadModifier) === 0) {
                appCore.clearHotkey(appCore.hotkeyCaptureAction)
                return
            }
            if (!appCore.nativeHotkeyCaptureSupported) {
                seq = view.buildKeySequence(event)
                if (seq.length > 0) {
                    appCore.updateHotkey(appCore.hotkeyCaptureAction, seq)
                }
            }
        }

        Keys.onReleased: function(event) {
            var seq = ""
            if (!appCore.hotkeyCaptureActive)
                return
            event.accepted = true
            if (!appCore.nativeHotkeyCaptureSupported &&
                (event.key === Qt.Key_Print || event.key === Qt.Key_SysReq || (Qt.platform.os === "windows" && event.nativeVirtualKey === 0x2C))) {
                seq = view.buildKeySequence(event)
                if (seq.length > 0) {
                    appCore.updateHotkey(appCore.hotkeyCaptureAction, seq)
                }
            }
        }
    }

    Connections {
        target: appCore
        function onHotkeyCaptureChanged() {
            if (appCore.hotkeyCaptureActive) {
                hotkeyCaptureSink.forceActiveFocus()
            }
        }
    }

    component ActionBtn: StageButton {
        implicitHeight: 36
    }

    component Panel: Rectangle {
        id: panel

        default property alias rows: panelCol.data
        property string heading: ""

        Layout.fillWidth: true
        implicitHeight: panelCol.implicitHeight + 12
        radius: view.cardRadius + 2
        color: Theme.panel

        ColumnLayout {
            id: panelCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.topMargin: 6
            spacing: 0

            Text {
                visible: panel.heading.length > 0
                Layout.leftMargin: 24
                Layout.topMargin: 14
                text: panel.heading
                font: appCore.titleFont(24)
                color: Theme.ink
            }
        }
    }

    component SettingRow: Item {
        id: setRow

        default property alias trailingControl: rightSlot.data
        property string titleText: ""
        property string descriptionText: ""

        Layout.fillWidth: true
        implicitHeight: Math.max(view.rowMinHeight, Math.max(textCol.implicitHeight, rightSlot.implicitHeight) + 26)

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 24
            anchors.rightMargin: 24
            spacing: 18

            ColumnLayout {
                id: textCol
                Layout.fillWidth: true
                spacing: 2

                Text {
                    Layout.fillWidth: true
                    text: setRow.titleText
                    wrapMode: Text.WordWrap
                    font.family: Theme.fontSans
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: Theme.ink
                }

                Text {
                    visible: text.length > 0
                    Layout.fillWidth: true
                    text: setRow.descriptionText
                    font.family: Theme.fontSans
                    font.pixelSize: 14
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
        Layout.leftMargin: 24
        Layout.rightMargin: 24
        Layout.preferredHeight: 1
        color: Theme.divider
    }

    Component {
        id: replayPage

        ColumnLayout {
            spacing: 16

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

            Panel {
                SettingRow {
                    visible: appCore.backendAvailable
                    titleText: qsTr("Anlık tekrarı aç")
                    descriptionText: appCore.saveReplayShortcut.length > 0
                        ? qsTr("Son anları arka planda bellekte tutar; %1 tuşuna basınca klibi kaydeder.").arg(appCore.saveReplayShortcut)
                        : qsTr("Son anları arka planda bellekte tutar. Kaydetmek için bir kısayol seç.")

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
                    titleText: qsTr("Başlatma modu")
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
                    visible: Qt.platform.os === "windows"
                    titleText: qsTr("Oyun dışında ekranı gizle")
                    descriptionText: qsTr("Tam ekran bir oyun önde değilken anlık tekrara siyah görüntü kaydeder, ses devam eder. Oyunu pencerede oynuyorsan kapalı tut.")

                    ToggleSwitch {
                        objectName: "hideDesktopSwitch"
                        checked: configManager.hideDesktop
                        onToggled: function() { appCore.setHideDesktop(!configManager.hideDesktop) }
                    }
                }

                RowDivider {
                    visible: Qt.platform.os === "windows"
                }

                SettingRow {
                    titleText: qsTr("Klip süresi")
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
                    titleText: qsTr("Bellek sınırı")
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
        }
    }

    Component {
        id: videoPage

        ColumnLayout {
            spacing: 16

            Panel {
                SettingRow {
                    titleText: qsTr("Çözünürlük")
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
                    titleText: qsTr("Kare hızı")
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
                    titleText: qsTr("Codec")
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
                    titleText: qsTr("Klip boyutu")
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
                    titleText: qsTr("Yakalama yöntemi")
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
                    titleText: qsTr("Hedef monitör")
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
                        color: Qt.rgba(1.0, 0.847, 0.290, 0.08)
                        border.width: Theme.borderWidth
                        border.color: Qt.rgba(1.0, 0.847, 0.290, 0.28)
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
                            color: Qt.rgba(1.0, 0.847, 0.290, 0.16)
                            border.width: Theme.borderWidth
                            border.color: Qt.rgba(1.0, 0.847, 0.290, 0.42)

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
                    titleText: qsTr("HDR yakalama")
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
                    titleText: qsTr("Oyun performans modu")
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
                    titleText: qsTr("Oyun içi GPU çözme koruması")
                    descriptionText: qsTr("Oyun açıkken editör oynatımını işlemciye alarak ekran kartı belleğini korur.")

                    ToggleSwitch {
                        checked: configManager.disableHwDecodeDuringGame
                        onToggled: function(val) {
                            appCore.setDisableHwDecodeDuringGame(val)
                        }
                    }
                }
            }
        }
    }

    Component {
        id: audioPage

        ColumnLayout {
            spacing: 16

            Panel {
                SettingRow {
                    titleText: qsTr("Ses cihazları ve uygulamalar")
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
                                anchors.leftMargin: 24
                                anchors.rightMargin: 24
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
        }
    }

    Component {
        id: keysPage

        ColumnLayout {
            spacing: 16

            Panel {
                SettingRow {
                    visible: appCore.portalShortcutsActive
                    titleText: qsTr("Portal kısayolları")
                    descriptionText: qsTr("Etkin global kısayolları sistem ayarlarından düzenleyin.")

                    ActionBtn {
                        text: qsTr("Sistem Kısayol Ayarları")
                        onClicked: appCore.openSystemShortcutConfig()
                    }
                }

                RowDivider {
                    visible: appCore.portalShortcutsActive
                }

                Repeater {
                    model: appCore.hotkeyBindingsSummary

                    delegate: ColumnLayout {
                        id: hkDelegate

                        required property var modelData
                        required property int index

                        Layout.fillWidth: true
                        spacing: 0

                        RowDivider {
                            visible: hkDelegate.index > 0
                        }

                        Item {
                            Layout.fillWidth: true
                            implicitHeight: 52

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 24
                                anchors.rightMargin: 24
                                spacing: 12

                                Text {
                                    Layout.fillWidth: true
                                    text: hkDelegate.modelData.label
                                    font.family: Theme.fontSans
                                    font.pixelSize: 14
                                    font.weight: Font.Medium
                                    color: Theme.ink
                                    elide: Text.ElideRight
                                }

                                Rectangle {
                                    visible: Boolean(hkDelegate.modelData.conflicted)
                                    implicitHeight: 24
                                    implicitWidth: conflictLbl.implicitWidth + 14
                                    radius: Theme.pillRadius
                                    color: Theme.warningSubtle
                                    border.width: Theme.borderWidth
                                    border.color: Theme.statusWarning

                                    Text {
                                        id: conflictLbl
                                        anchors.centerIn: parent
                                        text: qsTr("Çakışma")
                                        font.family: Theme.fontSans
                                        font.pixelSize: 11
                                        font.weight: Font.Bold
                                        color: Theme.statusWarning
                                    }
                                }

                                Rectangle {
                                    id: keyCaptureBox

                                    readonly property bool capturing: appCore.hotkeyCaptureActive &&
                                        appCore.hotkeyCaptureAction === hkDelegate.modelData.action
                                    readonly property string keys:
                                        view.keyLabel(hkDelegate.modelData.displaySequence || hkDelegate.modelData.sequence)

                                    implicitHeight: 32
                                    implicitWidth: Math.max(138, keyText.implicitWidth + 28)
                                    radius: Theme.pillRadius
                                    color: keyCaptureBox.capturing
                                        ? Theme.surfaceRaised
                                        : (keyMouse.containsMouse ? Theme.surfaceRaised : Theme.surfaceHover)
                                    border.width: (keyCaptureBox.capturing || hkDelegate.modelData.conflicted) ? 1 : 0
                                    border.color: keyCaptureBox.capturing
                                        ? Theme.primary
                                        : (hkDelegate.modelData.conflicted ? Theme.statusWarning : "transparent")

                                    Text {
                                        id: keyText
                                        anchors.centerIn: parent
                                        text: keyCaptureBox.capturing
                                            ? (appCore.hotkeyCapturePreview.length > 0
                                                ? view.keyLabel(appCore.hotkeyCapturePreview)
                                                : qsTr("Tuşa basın, Esc kaldırır"))
                                            : keyCaptureBox.keys || qsTr("Yok")
                                        font: appCore.monoFont(12, false, 0.0, true)
                                        color: keyCaptureBox.capturing
                                            ? Theme.primary
                                            : (hkDelegate.modelData.conflicted ? Theme.statusWarning
                                                : (keyCaptureBox.keys.length > 0 ? Theme.ink : Theme.mute))
                                    }

                                    MouseArea {
                                        id: keyMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.BackButton | Qt.ForwardButton
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: function(mouse) {
                                            var mSeq = ""
                                            if (appCore.hotkeyCaptureActive &&
                                                !appCore.nativeHotkeyCaptureSupported &&
                                                (mouse.button === Qt.MiddleButton ||
                                                 mouse.button === Qt.BackButton ||
                                                 mouse.button === Qt.ForwardButton)) {
                                                mSeq = view.buildMouseSequence(mouse.button, mouse.modifiers)
                                                if (mSeq.length > 0) {
                                                    appCore.updateHotkey(appCore.hotkeyCaptureAction, mSeq)
                                                }
                                                return
                                            }
                                            if (mouse.button === Qt.LeftButton) {
                                                if (keyCaptureBox.capturing) {
                                                    appCore.cancelHotkeyCapture()
                                                } else {
                                                    appCore.beginHotkeyCapture(hkDelegate.modelData.action)
                                                    hotkeyCaptureSink.forceActiveFocus()
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: osdPage

        ColumnLayout {
            spacing: 16

            Panel {
                SettingRow {
                    titleText: qsTr("Köşe bildirimi (OSD)")
                    descriptionText: qsTr("Kayıt, ekran görüntüsü ve dışa aktarma sonrası ekran köşesinde bildirim gösterir.")

                    ToggleSwitch {
                        checked: configManager.osdEnabled
                        onToggled: function(val) {
                            appCore.setOsdEnabled(val)
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    enabled: configManager.osdEnabled
                    opacity: configManager.osdEnabled ? 1.0 : 0.45
                    titleText: qsTr("Süre göstergesi")
                    descriptionText: qsTr("Bildirimin kapanmasına kalan süre simgenin çevresinde ya da altta çizgi olarak gösterilir.")

                    SegmentedControl {
                        controlRadius: view.controlRadius
                        options: view.osdProgressStyleOptions
                        currentValue: configManager.osdProgressStyle
                        onSelected: function(val) {
                            appCore.setOsdProgressStyle(val)
                            appCore.testOsdNotification()
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    enabled: configManager.osdEnabled
                    opacity: configManager.osdEnabled ? 1.0 : 0.45
                    titleText: qsTr("Ekran görüntüsü bildirimi")
                    descriptionText: qsTr("Ekran görüntüsü alındığında köşe bildirimi gösterir.")

                    ToggleSwitch {
                        checked: configManager.osdOnScreenshot
                        onToggled: function(val) {
                            appCore.setOsdOnScreenshot(val)
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    enabled: configManager.osdEnabled
                    opacity: configManager.osdEnabled ? 1.0 : 0.45
                    titleText: qsTr("Arka plan bulanıklığı")
                    descriptionText: qsTr("Bildirimin arkasındaki oyun veya masaüstü görüntüsünü bulanıklaştırır.")

                    SegmentedControl {
                        controlRadius: view.controlRadius
                        options: view.osdBlurOptions
                        currentValue: configManager.osdBlur
                        onSelected: function(val) {
                            appCore.setOsdBlur(val)
                            appCore.testOsdNotification()
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    enabled: configManager.osdEnabled
                    opacity: configManager.osdEnabled ? 1.0 : 0.45
                    titleText: qsTr("Cam efekti")
                    descriptionText: qsTr("Yarı saydam yüzey, ışık yansıması ve parlak kenar ekler. Bulanıklıkla birlikte buzlu cam görünümü verir.")

                    ToggleSwitch {
                        checked: configManager.osdGlassEffect
                        onToggled: function(val) {
                            appCore.setOsdGlassEffect(val)
                            appCore.testOsdNotification()
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    enabled: configManager.osdEnabled
                    opacity: configManager.osdEnabled ? 1.0 : 0.45
                    titleText: qsTr("Bildirim konumu")
                    descriptionText: qsTr("Bildirimin ekranın hangi köşesinde çıkacağı.")

                    SegmentedControl {
                        controlRadius: view.controlRadius
                        options: view.osdPositionOptions
                        currentValue: configManager.osdPosition
                        onSelected: function(val) {
                            appCore.setOsdPosition(val)
                            appCore.testOsdNotification()
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    enabled: configManager.osdEnabled
                    opacity: configManager.osdEnabled ? 1.0 : 0.45
                    titleText: qsTr("Bildirim boyutu")
                    descriptionText: qsTr("Bildirimin ekrandaki boyutu.")

                    SegmentedControl {
                        controlRadius: view.controlRadius
                        options: view.osdSizeOptions
                        currentValue: configManager.osdSize
                        onSelected: function(val) {
                            appCore.setOsdSize(val)
                            appCore.testOsdNotification()
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    enabled: configManager.osdEnabled
                    opacity: configManager.osdEnabled ? 1.0 : 0.45
                    titleText: qsTr("Bildirim opaklığı")
                    descriptionText: qsTr("Bildirimin oyun ve masaüstü üzerindeki saydamlık düzeyi.")

                    RowLayout {
                        spacing: 12

                        DarkSlider {
                            id: osdOpacitySlider
                            Layout.preferredWidth: 180
                            from: 40
                            to: 100
                            stepSize: 5

                            Binding {
                                target: osdOpacitySlider
                                property: "value"
                                value: configManager.osdOpacityPct
                                when: !osdOpacitySlider.pressed
                                restoreMode: Binding.RestoreNone
                            }

                            readonly property int displayPct: Math.round(value)

                            onPressedChanged: {
                                if (!pressed) {
                                    appCore.setOsdOpacityPct(Math.round(value))
                                    appCore.testOsdNotification()
                                }
                            }
                            onMoved: {
                                if (!pressed) {
                                    appCore.setOsdOpacityPct(Math.round(value))
                                    appCore.testOsdNotification()
                                }
                            }
                        }

                        Rectangle {
                            implicitHeight: 28
                            implicitWidth: Math.max(58, osdOpacityValText.implicitWidth + 18)
                            radius: Theme.pillRadius
                            color: Theme.surfaceHover

                            Text {
                                id: osdOpacityValText
                                anchors.centerIn: parent
                                text: qsTr("%%1").arg(osdOpacitySlider.displayPct)
                                font: appCore.monoFont(12, false, 0.0, true)
                                color: Theme.primary
                            }
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    enabled: configManager.osdEnabled
                    opacity: configManager.osdEnabled ? 1.0 : 0.45
                    titleText: qsTr("Bildirim süresi")
                    descriptionText: qsTr("Bildirimin ekranda kalma süresi.")

                    SegmentedControl {
                        controlRadius: view.controlRadius
                        options: view.osdDurationOptions
                        currentValue: configManager.osdDurationMs
                        onSelected: function(val) {
                            appCore.setOsdDurationMs(val)
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    enabled: configManager.osdEnabled
                    opacity: configManager.osdEnabled ? 1.0 : 0.45
                    titleText: qsTr("Bildirim sesi")
                    descriptionText: configManager.osdSound === "file"
                        ? qsTr("Seçili ses: %1").arg(view.fileNameFromPath(configManager.osdSoundPath))
                        : qsTr("Seçince bir kez çalar.")

                    ActionBtn {
                        visible: configManager.osdSound === "file"
                        text: qsTr("Değiştir")
                        onClicked: appCore.browseOsdSoundFile()
                    }

                    SegmentedControl {
                        objectName: "osdSoundControl"
                        controlRadius: view.controlRadius
                        options: view.osdSoundOptions
                        currentValue: configManager.osdSound
                        onSelected: function(val) { appCore.setOsdSound(val) }
                    }
                }

                RowDivider {}

                SettingRow {
                    enabled: configManager.osdEnabled
                    opacity: configManager.osdEnabled ? 1.0 : 0.45
                    titleText: qsTr("Bildirimi dene")
                    descriptionText: qsTr("Örnek bir bildirim gösterir ve sesini çalar.")

                    ActionBtn {
                        text: qsTr("Dene")
                        onClicked: appCore.testOsdNotification()
                    }

                    ActionBtn {
                        text: qsTr("Tüm türleri dene")
                        onClicked: appCore.testOsdShowcase()
                    }
                }
            }
        }
    }

    Component {
        id: storagePage

        ColumnLayout {
            spacing: 16

            Panel {
                SettingRow {
                    titleText: qsTr("Kayıt klasörü")
                    descriptionText: configManager.outputDirectory

                    ActionBtn {
                        text: qsTr("Klasör Seç")
                        onClicked: appCore.browseOutputDirectory()
                    }

                    ActionBtn {
                        text: qsTr("Klasörü Aç")
                        onClicked: appCore.openOutputDirectory()
                    }
                }

                RowDivider {}

                SettingRow {
                    titleText: qsTr("Dosya adı şablonu")
                    descriptionText: qsTr("Değişkenler: {game}, {date}, {time}  ·  Örnek: %1").arg(view.previewFilename(templateField.text))

                    TextField {
                        id: templateField
                        implicitWidth: 210
                        implicitHeight: 34
                        leftPadding: 12
                        rightPadding: 12
                        text: configManager.filenameTemplate
                        font: appCore.monoFont(12, false, 0.0, false)
                        color: Theme.ink
                        selectByMouse: true
                        onEditingFinished: appCore.setFilenameTemplate(text)
                        Keys.onEscapePressed: {
                            text = Qt.binding(function() { return configManager.filenameTemplate })
                            focus = false
                        }

                        background: Rectangle {
                            radius: Theme.pillRadius
                            color: Theme.surfaceElevated
                            border.width: Theme.borderWidth
                            border.color: templateField.activeFocus ? Theme.primary : Theme.hairlineStrong
                        }
                    }

                    ActionBtn {
                        text: qsTr("Uygula")
                        onClicked: appCore.setFilenameTemplate(templateField.text)
                    }
                }

                RowDivider {}

                SettingRow {
                    titleText: qsTr("Oyuna göre alt klasör")
                    descriptionText: qsTr("Video kayıtlarını oyuna göre ayrı klasörlere koyar. Ekran görüntüleri Screenshots, dışa aktarımlar Exports klasörüne gider.")

                    ToggleSwitch {
                        checked: configManager.subfolderByGame
                        onToggled: function(val) {
                            appCore.setSubfolderByGame(val)
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    titleText: qsTr("Otomatik depolama kotası")
                    descriptionText: qsTr("Klasör belirlenen boyutu aştığında favori olmayan en eski kayıtları çöp kutusuna taşır.")

                    ToggleSwitch {
                        checked: configManager.quotaEnabled
                        onToggled: function(val) {
                            appCore.setQuotaEnabled(val)
                        }
                    }
                }

                RowDivider {
                    visible: configManager.quotaEnabled
                }

                SettingRow {
                    visible: configManager.quotaEnabled
                    titleText: qsTr("Depolama sınırı")
                    descriptionText: qsTr("Kayıt klasörünün ulaşabileceği en fazla boyut (0 GB = Sınırsız).")

                    RowLayout {
                        spacing: 12

                        DarkSlider {
                            id: quotaSlider
                            Layout.preferredWidth: 210
                            from: 0
                            to: 100
                            stepSize: 1
                            fillColor: quotaSlider.displayGb > 0 ? Theme.primary : Theme.faint

                            Binding {
                                target: quotaSlider
                                property: "value"
                                value: configManager.quotaMaxGb
                                when: !quotaSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }

                            readonly property int displayGb: Math.round(value)

                            onPressedChanged: {
                                if (!pressed) {
                                    appCore.setQuotaMaxGb(Math.round(value))
                                }
                            }
                            onMoved: {
                                if (!pressed) {
                                    appCore.setQuotaMaxGb(Math.round(value))
                                }
                            }
                        }

                        Rectangle {
                            implicitHeight: 28
                            implicitWidth: Math.max(76, quotaValText.implicitWidth + 20)
                            radius: Theme.pillRadius
                            color: Theme.surfaceHover

                            Text {
                                id: quotaValText
                                anchors.centerIn: parent
                                text: quotaSlider.displayGb === 0
                                    ? qsTr("Sınırsız")
                                    : qsTr("%1 GB").arg(quotaSlider.displayGb)
                                font: appCore.monoFont(12, false, 0.0, true)
                                color: quotaSlider.displayGb === 0 ? Theme.mute : Theme.primary
                            }
                        }
                    }
                }
            }

            Panel {
                heading: qsTr("Ekran görüntüsü")

                SettingRow {
                    titleText: qsTr("Dosya biçimi")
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
                    titleText: qsTr("Sıkıştırma kalitesi")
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
                    titleText: qsTr("Panoya otomatik kopyala")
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

    Component {
        id: lookPage

        ColumnLayout {
            spacing: 16

            Panel {
                SettingRow {
                    titleText: qsTr("Arayüz dili")
                    descriptionText: qsTr("Menüler, ayarlar ve bildirimler için kullanılacak dil.")

                    SegmentedControl {
                        controlRadius: view.controlRadius
                        options: view.languageOptions
                        currentValue: appCore.currentLanguage
                        onSelected: function(val) {
                            appCore.setLanguage(val)
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    titleText: qsTr("Arayüz yoğunluğu")
                    descriptionText: qsTr("Satırların ve kartların yerleşim sıklığı.")

                    SegmentedControl {
                        controlRadius: view.controlRadius
                        options: view.densityOptions
                        currentValue: configManager.densityPreset
                        onSelected: function(val) {
                            appCore.setDensityPreset(val)
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    titleText: qsTr("Köşe yuvarlaklığı")
                    descriptionText: qsTr("Kartların ve düğmelerin köşe yuvarlaklığı.")

                    SegmentedControl {
                        controlRadius: view.controlRadius
                        options: view.radiusOptions
                        currentValue: configManager.cornerRadiusPreset
                        onSelected: function(val) {
                            appCore.setCornerRadiusPreset(val)
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    titleText: qsTr("Yazı tipi")
                    descriptionText: qsTr("Arayüz genelinde kullanılacak yazı tipi.")

                    DarkComboBox {
                        id: fontCombo

                        implicitWidth: 210
                        implicitHeight: 34
                        popupRadius: view.cardRadius
                        maxPopupHeight: 280
                        model: view.fontOptions
                        textRole: "label"
                        valueRole: "value"
                        currentIndex: view.fontIndexFor(configManager.fontFamily)

                        onActivated: function(idx) {
                            if (idx >= 0 && idx < view.fontOptions.length) {
                                appCore.setFontFamily(view.fontOptions[idx].value)
                            }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: appPage

        ColumnLayout {
            spacing: 16

            Panel {
                SettingRow {
                    titleText: qsTr("Sistemle başlat")
                    descriptionText: qsTr("Bilgisayar açıldığında uygulamayı arka planda hazır başlatır.")

                    ToggleSwitch {
                        checked: configManager.startWithSystem
                        onToggled: function(val) {
                            appCore.setStartWithSystem(val)
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    titleText: qsTr("Açılış sayfası")
                    descriptionText: qsTr("Uygulama açıldığında gösterilen sayfa.")

                    SegmentedControl {
                        objectName: "startPageControl"
                        options: [{ value: "home", label: qsTr("Ana sayfa") }, { value: "clips", label: qsTr("Klipler") }]
                        currentValue: configManager.startPage
                        onSelected: function(value) { appCore.setStartPage(value) }
                    }
                }

                RowDivider {}

                SettingRow {
                    titleText: qsTr("Tepside başlat")
                    descriptionText: qsTr("Uygulama açılışında pencere göstermeden doğrudan sistem tepsisinde başlar.")

                    ToggleSwitch {
                        checked: configManager.startMinimizedToTray
                        onToggled: function(val) {
                            appCore.setStartMinimizedToTray(val)
                        }
                    }
                }

                RowDivider {
                    visible: updater.supported
                }

                SettingRow {
                    visible: updater.supported
                    titleText: qsTr("Otomatik güncelleme")
                    descriptionText: view.updateStatusText(updater.state)

                    ActionBtn {
                        visible: updater.state !== "ready" && updater.state !== "available"
                        enabled: updater.state !== "checking" && updater.state !== "downloading"
                        text: qsTr("Denetle")
                        onClicked: updater.check()
                    }

                    ActionBtn {
                        visible: updater.state === "ready"
                        text: qsTr("Yeniden Başlat")
                        onClicked: appCore.restartToUpdate()
                    }

                    ActionBtn {
                        visible: updater.state === "available"
                        text: qsTr("İndir")
                        onClicked: updater.openReleasePage()
                    }

                    ToggleSwitch {
                        checked: configManager.autoUpdate
                        onToggled: function(val) {
                            appCore.setAutoUpdate(val)
                        }
                    }
                }

                RowDivider {
                    visible: Qt.platform.os === "windows"
                }

                SettingRow {
                    visible: Qt.platform.os === "windows"
                    titleText: qsTr("Yönetici olarak başlat")
                    descriptionText: qsTr("Oturum açıldığında UAC uyarısı çıkarmadan yönetici yetkisiyle başlatır.")

                    ToggleSwitch {
                        checked: configManager.runAsAdmin
                        onToggled: function(val) {
                            appCore.setRunAsAdmin(val)
                        }
                    }
                }

                RowDivider {}

                SettingRow {
                    titleText: qsTr("Silmeden önce onay iste")
                    descriptionText: qsTr("Kayıtları silmeden önce ikinci bir onay ister.")

                    ToggleSwitch {
                        checked: configManager.confirmBeforeDelete
                        onToggled: function(val) {
                            appCore.setConfirmBeforeDelete(val)
                        }
                    }
                }
            }

            Panel {
                SettingRow {
                    titleText: qsTr("Ayar ve günlük klasörleri")
                    descriptionText: qsTr("Ayar dosyasının ve sorun giderme günlüklerinin bulunduğu klasörleri açın.")

                    ActionBtn {
                        text: qsTr("Ayar Klasörü")
                        onClicked: appCore.openConfigDirectory()
                    }

                    ActionBtn {
                        text: qsTr("Günlük Klasörü")
                        onClicked: appCore.openLogDirectory()
                    }
                }
            }
        }
    }

    Image {
        anchors.fill: parent
        fillMode: Image.PreserveAspectCrop
        source: clipModel.count > 0 ? clipMedia.backdropUrl(clipModel.thumbnailAt(0)) : ""
        asynchronous: true
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: Qt.rgba(0.027, 0.027, 0.031, 0.92) }
            GradientStop { position: 0.45; color: Qt.rgba(0.027, 0.027, 0.031, 0.76) }
            GradientStop { position: 1.0; color: Qt.rgba(0.027, 0.027, 0.031, 0.80) }
        }
    }

    Column {
        id: categoryList
        x: view.contentPadding
        y: 40
        width: Math.min(300, Math.max(190, view.width * 0.22))
        spacing: 8

        Repeater {
            model: view.categories

            delegate: Item {
                id: catItem

                required property var modelData
                readonly property bool active: view.category === catItem.modelData.value
                readonly property bool visualFocus: catItem.activeFocus

                objectName: "settingsCategory_" + catItem.modelData.value
                width: catText.implicitWidth + 8
                height: catItem.active ? 68 : 42
                activeFocusOnTab: true
                Keys.onReturnPressed: view.category = catItem.modelData.value
                Keys.onSpacePressed: view.category = catItem.modelData.value

                Text {
                    id: catText
                    text: catItem.modelData.label
                    font: appCore.titleFont((catItem.active ? 48 : 32) - (view.narrow ? 7 : 0), !catItem.active)
                    color: catItem.active || catMouse.containsMouse ? Theme.ink : Theme.dim
                }

                Rectangle {
                    visible: catItem.active
                    anchors.bottom: parent.bottom
                    width: 44
                    height: 4
                    color: Theme.primary
                }

                MouseArea {
                    id: catMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: view.category = catItem.modelData.value
                }
            }
        }
    }

    Item {
        id: mainArea
        anchors.left: categoryList.right
        anchors.leftMargin: 28
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: Math.min(940, view.width - x - view.contentPadding)

        RowLayout {
            id: factRow
            y: 40
            width: parent.width
            spacing: view.narrow ? 28 : 44

            Repeater {
                model: view.facts

                delegate: Column {
                    id: fact
                    required property var modelData

                    Text {
                        text: fact.modelData.value
                        font: appCore.titleFont(view.narrow ? 40 : 50)
                        color: Theme.ink
                    }
                    Text {
                        text: fact.modelData.label
                        font.family: Theme.fontSans
                        font.pixelSize: 15
                        color: Theme.mute
                    }
                }
            }

            Item { Layout.fillWidth: true }

            Column {
                visible: (view.category === "video" || view.category === "replay") && view.clipSizeText.length > 0

                Text {
                    anchors.right: parent.right
                    text: view.clipSizeText
                    font: appCore.titleFont(view.narrow ? 40 : 50)
                    color: Theme.primary
                }
                Text {
                    anchors.right: parent.right
                    text: configManager.targetClipSizeMb > 0
                        ? qsTr("%1 saniyelik klip, en fazla").arg(configManager.replayDurationSec)
                        : qsTr("%1 saniyelik klip, yaklaşık").arg(configManager.replayDurationSec)
                    font.family: Theme.fontSans
                    font.pixelSize: 15
                    color: Theme.mute
                }
            }
        }

        Flickable {
            id: pageFlick
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: factRow.bottom
            anchors.topMargin: 26
            anchors.bottom: parent.bottom
            clip: true
            interactive: false
            boundsBehavior: Flickable.StopAtBounds
            contentWidth: width
            contentHeight: pageLoader.height + view.contentPadding
            ScrollBar.vertical: DarkScrollBar {}

            SmoothWheelHandler {
                flickable: pageFlick
                pixelsPerNotch: 150
            }

            Loader {
                id: pageLoader
                width: pageFlick.width
                onLoaded: pageFlick.contentY = 0
                sourceComponent: {
                    switch (view.category) {
                    case "video": return videoPage
                    case "audio": return audioPage
                    case "keys": return keysPage
                    case "osd": return osdPage
                    case "storage": return storagePage
                    case "look": return lookPage
                    case "app": return appPage
                    default: return replayPage
                    }
                }
            }
        }
    }
}
