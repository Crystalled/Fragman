#pragma once

#include <QAbstractNativeEventFilter>
#include <QElapsedTimer>
#include <QList>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include <array>
#include <memory>

namespace fragman {

class ConfigManager;
class LinuxHotkeyBackend;

class HotkeyManager : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    enum class HotkeyAction {
        SaveReplay = 0,
        ToggleReplay = 1,
        ToggleRecording = 2,
        CaptureFullscreen = 3,
        CaptureRegion = 4,
        AddBookmark = 5,
        SaveLongReplay = 6,
        EditScreenshot = 7
    };
    static constexpr int kActionCount = 8;
    Q_ENUM(HotkeyAction)

    struct HotkeyBinding {
        HotkeyAction action = HotkeyAction::SaveReplay;
        QString configKey;
        QString sequence;
        bool isMouseButton = false;
        quint32 modifiers = 0;
        quint32 virtualKey = 0;
        bool valid = false;
        bool conflicted = false;
        bool nativeHotKeyRegistered = false;
    };

    enum ModifierFlag : quint32 {
        ModNone = 0x00,
        ModAlt = 0x01,
        ModCtrl = 0x02,
        ModShift = 0x04,
        ModWin = 0x08
    };

    explicit HotkeyManager(ConfigManager* config = nullptr, QObject* parent = nullptr);
    ~HotkeyManager() override;

    bool initialize(bool registerNativeHooks = true);
    void shutdown();

    void loadFromConfig();
    bool saveToConfig() const;

    bool setBinding(HotkeyAction action, const QString& sequence);
    bool clearBinding(HotkeyAction action);
    bool resetBinding(HotkeyAction action);
    void resetBindings();
    bool isCustomized(HotkeyAction action) const;
    QString bindingSequence(HotkeyAction action) const;
    HotkeyBinding binding(HotkeyAction action) const;
    QList<HotkeyBinding> bindings() const;
    QVariantList bindingsSummary() const;
    // The keys that really work, the desktop may have given others.
    QString displaySequence(HotkeyAction action) const;

    bool hasConflict(HotkeyAction action) const;
    int conflictCount() const;
    bool nativeRegistrationActive() const;
    bool usesPortalShortcuts() const;
    // False where only the desktop can change the keys.
    bool canChangeKeys() const;
    bool openSystemShortcutConfig();

    void beginCapture(HotkeyAction action);
    void cancelCapture();
    bool isCapturing() const;
    HotkeyAction captureAction() const;
    QString capturePreview() const;
    bool nativeCaptureSupported() const;

    Q_INVOKABLE void triggerAction(HotkeyAction action);

    static HotkeyBinding parseSequence(HotkeyAction action, const QString& configKey, const QString& rawSequence);
    static QString formatDisplaySequence(const HotkeyBinding& binding);
    static QString toXdgPreferredTrigger(const HotkeyBinding& binding);
    static QString fromXdgTriggerDescription(const QString& desc);
    static QString sequenceFromWin32Key(quint32 modifiers, quint32 virtualKey, bool isMouseButton);
    static QString defaultSequence(HotkeyAction action);
    static QString configKeyForAction(HotkeyAction action);
    static QString actionDisplayName(HotkeyAction action);

signals:
    void actionTriggered(fragman::HotkeyManager::HotkeyAction action);
    void bindingsChanged();
    void conflictsChanged();
    void captureStateChanged();
    void bindingRejected(const QString& reason);

protected:
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    bool applyBindings(const QList<HotkeyBinding>& wanted);
    HotkeyBinding standardBinding(HotkeyAction action) const;
    static HotkeyBinding standardBinding(HotkeyAction action, const HotkeyBinding& save);
    QList<HotkeyBinding> replacedDefaults() const;
    void finishKeyUpdate();
    void detectConflicts();
    QString displaySequence(const HotkeyBinding& binding) const;
    QString rejectionReason(const HotkeyBinding& binding) const;
    void registerNativeHotkeys();
    void unregisterNativeHotkeys();
    void updateCapturePreview();
    void pollAsyncKeyStates();
    void dispatchNativeAction(HotkeyAction action);
    void applyPortalBindings(const QMap<HotkeyAction, QString>& portalBindings);

    ConfigManager* m_config = nullptr;
    QList<HotkeyBinding> m_bindings;
    QMap<HotkeyAction, QString> m_portalTriggerDescriptions;
#ifdef __linux__
    std::unique_ptr<LinuxHotkeyBackend> m_linuxBackend;
#endif
    int m_conflictCount = 0;
    bool m_nativeHooksEnabled = false;
    bool m_nativeRegistered = false;
    quintptr m_rawInputHwnd = 0;
    bool m_rawMouseRegistered = false;
    bool m_rawKeyboardRegistered = false;
    bool m_capturing = false;
    HotkeyAction m_captureAction = HotkeyAction::SaveReplay;
    QString m_capturePreview;
    QSet<quint32> m_pressedRawVks;
    QElapsedTimer m_captureCooldownTimer;
    QElapsedTimer m_actionDebounceClock;
    std::array<qint64, kActionCount> m_lastActionTriggerMs{{-1000, -1000, -1000, -1000, -1000, -1000, -1000, -1000}};
    std::array<bool, kActionCount> m_polledBindingDown{};
    QTimer* m_pollTimer = nullptr;
};

}
