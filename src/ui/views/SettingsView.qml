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
        { value: "ring", label: qsTr("Halka") },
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
                appCore.cancelHotkeyCapture()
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

    component ActionBtn: Button {
        id: actBtn

        implicitHeight: 34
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

    component SectionCard: Rectangle {
        id: secCard

        default property alias cardBody: innerCol.data
        property string titleText: ""
        property string subtitleText: ""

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
                implicitHeight: secCard.subtitleText.length > 0 ? 62 : 44

                ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 18
                    anchors.rightMargin: 18
                    anchors.topMargin: 12
                    anchors.bottomMargin: 10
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
                text: qsTr("Ayarlar")
                font: appCore.displayFont(28, -0.3)
                color: Theme.ink
            }

            Text {
                text: qsTr("Dil, görünüm, kayıt klasörü, bildirimler ve kısayol ayarları.")
                font.family: Theme.fontSans
                font.pixelSize: 13
                color: Theme.mute
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }

        SectionCard {
            titleText: qsTr("Genel ve Görünüm")
            subtitleText: qsTr("Dil seçimi, arayüz görünümü ve başlangıç tercihleri.")

            SettingRow {
                titleText: qsTr("Arayüz Dili")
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
                titleText: qsTr("Arayüz Yoğunluğu")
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
                titleText: qsTr("Köşe Yuvarlaklığı")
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
                titleText: qsTr("Yazı Tipi")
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

            RowDivider {}

            SettingRow {
                titleText: qsTr("Sistemle Başlat")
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
                titleText: qsTr("Tepside Başlat")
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
                titleText: qsTr("Otomatik Güncelleme")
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
                titleText: qsTr("Yönetici Olarak Başlat")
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
                titleText: qsTr("Silmeden Önce Onay İste")
                descriptionText: qsTr("Kayıtları silmeden önce ikinci bir onay ister.")

                ToggleSwitch {
                    checked: configManager.confirmBeforeDelete
                    onToggled: function(val) {
                        appCore.setConfirmBeforeDelete(val)
                    }
                }
            }
        }

        SectionCard {
            titleText: qsTr("Depolama")
            subtitleText: qsTr("Kliplerin ve ekran görüntülerinin kaydedileceği klasör ve kota ayarları.")

            SettingRow {
                titleText: qsTr("Kayıt Klasörü")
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
                titleText: qsTr("Dosya Adı Şablonu")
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
                titleText: qsTr("Oyuna Göre Alt Klasör")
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
                titleText: qsTr("Otomatik Depolama Kotası")
                descriptionText: qsTr("Klasör belirlenen boyutu aştığında favori olmayan en eski kayıtları siler.")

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
                titleText: qsTr("Depolama Sınırı")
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

        SectionCard {
            titleText: qsTr("Köşe Bildirimleri")
            subtitleText: qsTr("Klip, ekran görüntüsü ve dışa aktarma bildirimlerinin görünümü ve konumu.")

            SettingRow {
                titleText: qsTr("Köşe Bildirimi (OSD)")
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
                titleText: qsTr("Süre Göstergesi")
                descriptionText: qsTr("Bildirimin kapanmasına kalan süre simgenin etrafında halka ya da altta çizgi olarak gösterilir.")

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
                titleText: qsTr("Ekran Görüntüsü Bildirimi")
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
                titleText: qsTr("Arka Plan Bulanıklığı")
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
                titleText: qsTr("Cam Efekti")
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
                titleText: qsTr("Bildirim Konumu")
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
                titleText: qsTr("Bildirim Boyutu")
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
                titleText: qsTr("Bildirim Opaklığı")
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
                titleText: qsTr("Bildirim Süresi")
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
                titleText: qsTr("Bildirim Sesi")
                descriptionText: configManager.osdSoundPath.length > 0
                    ? qsTr("Seçili ses: %1").arg(view.fileNameFromPath(configManager.osdSoundPath))
                    : qsTr("Varsayılan (Sessiz)")

                ActionBtn {
                    text: qsTr("Ses Seç")
                    onClicked: appCore.browseOsdSoundFile()
                }

                ActionBtn {
                    visible: configManager.osdSoundPath.length > 0
                    text: qsTr("Temizle")
                    onClicked: appCore.setOsdSoundPath("")
                }

                ActionBtn {
                    text: qsTr("Bildirimi Dene")
                    onClicked: appCore.testOsdNotification()
                }

                ActionBtn {
                    text: qsTr("Tüm Türleri Dene")
                    onClicked: appCore.testOsdShowcase()
                }
            }
        }

        SectionCard {
            titleText: appCore.hotkeyConflictCount > 0
                ? qsTr("Kısayollar (Çakışma: %1)").arg(appCore.hotkeyConflictCount)
                : qsTr("Kısayollar")
            subtitleText: appCore.portalShortcutsActive
                ? qsTr("Wayland genel kısayolları KDE/masaüstü portalı tarafından yönetilir.")
                : qsTr("Değiştirmek için kutuya tıklayıp yeni tuşlara basın; iptal için Esc.")

            SettingRow {
                visible: appCore.portalShortcutsActive
                titleText: qsTr("Portal Kısayolları")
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
                            anchors.leftMargin: 18
                            anchors.rightMargin: 18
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
                                            : qsTr("Tuşa basın..."))
                                        : view.keyLabel(hkDelegate.modelData.displaySequence || hkDelegate.modelData.sequence)
                                    font: appCore.monoFont(12, false, 0.0, true)
                                    color: keyCaptureBox.capturing
                                        ? Theme.primary
                                        : (hkDelegate.modelData.conflicted ? Theme.statusWarning : Theme.ink)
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

        SectionCard {
            titleText: qsTr("Uygulama Dosyaları")
            subtitleText: ""

            SettingRow {
                titleText: qsTr("Ayar ve Günlük Klasörleri")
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
