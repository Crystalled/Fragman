#pragma once

#include "core/HotkeyManager.h"

#include <QAbstractNativeEventFilter>
#include <QList>
#include <QMap>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <QVariantMap>

#include <cstdint>

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
#include <QDBusObjectPath>
class QDBusArgument;
class QDBusServiceWatcher;
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
struct xcb_connection_t;
struct _XCBKeySymbols;
using xcb_key_symbols_t = struct _XCBKeySymbols;
#endif

namespace fragman {

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
struct PortalShortcut {
    QString id;
    QVariantMap properties;
};

using PortalShortcutList = QList<PortalShortcut>;

QDBusArgument& operator<<(QDBusArgument& arg, const PortalShortcut& shortcut);
const QDBusArgument& operator>>(const QDBusArgument& arg, PortalShortcut& shortcut);
#endif

class LinuxHotkeyBackend : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    explicit LinuxHotkeyBackend(QObject* parent = nullptr);
    ~LinuxHotkeyBackend() override;

    bool initialize(const QList<HotkeyManager::HotkeyBinding>& bindings);
    void shutdown();
    void updateBindings(const QList<HotkeyManager::HotkeyBinding>& bindings, const QList<HotkeyManager::HotkeyAction>& chosen);
    bool openConfigureDialog();
    bool isPortalActive() const;
    bool canChangeKeys() const;
    // The name of the other program that already listens to these keys.
    QString keyOwner(const HotkeyManager::HotkeyBinding& binding);

    static int qtKeyFor(const HotkeyManager::HotkeyBinding& binding);
    static QString sequenceFromQtKey(int combination);
    // The program started by a command shortcut made in the KDE settings, whose own name can be anything.
    static QString commandShortcutProgram(const QString& desktopFile);

signals:
    void actionTriggered(fragman::HotkeyManager::HotkeyAction action);
    void portalBindingsSynced(const QMap<fragman::HotkeyManager::HotkeyAction, QString>& bindings);
    void portalStateChanged(bool active);

protected:
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

private:
#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
    void initializePortal(const QList<HotkeyManager::HotkeyBinding>& bindings);
    void createPortalSession();
    void schedulePortalSession(int delayMs);
    void shutdownPortal();
    void forgetPortalSession();
    void bindPortalShortcuts(const QList<HotkeyManager::HotkeyBinding>& bindings);
    void listPortalShortcuts();
    QString nextRequestToken();
    QString expectedRequestPath(const QString& token) const;
    void disconnectRequestSignal(QString& pathSlot, const char* slotSignature);
    void setPortalActive(bool active);
    void syncPortalBindings(QMap<HotkeyManager::HotkeyAction, QString> bindings);
    void setKdeKeys(const QList<HotkeyManager::HotkeyBinding>& previous, const QList<HotkeyManager::HotkeyAction>& chosen);

private slots:
    void onCreateSessionResponse(uint response, const QVariantMap& results);
    void onBindShortcutsResponse(uint response, const QVariantMap& results);
    void onListShortcutsResponse(uint response, const QVariantMap& results);
    void onPortalSessionClosed(const QVariantMap& details);
    void onPortalOwnerChanged(const QString& service, const QString& oldOwner, const QString& newOwner);
    void onPortalActivated(const QDBusObjectPath& sessionHandle,
                           const QString& shortcutId,
                           qulonglong timestamp,
                           const QVariantMap& options);
    void onPortalShortcutsChanged(const QDBusObjectPath& sessionHandle,
                                  const QList<fragman::PortalShortcut>& shortcuts);
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
private:
    struct GrabbedXcbKey {
        HotkeyManager::HotkeyAction action = HotkeyManager::HotkeyAction::SaveReplay;
        std::uint8_t keycode = 0;
        std::uint16_t baseModifiers = 0;
    };

    bool initializeX11(const QList<HotkeyManager::HotkeyBinding>& bindings);
    void shutdownX11();
    void detectXcbModifierMasks();
    void grabXcbKeys(const QList<HotkeyManager::HotkeyBinding>& bindings);
    void ungrabXcbKeys();
    bool xcbKeyFree(const HotkeyManager::HotkeyBinding& binding);
    std::uint16_t xcbModifiers(const HotkeyManager::HotkeyBinding& binding) const;
    QList<std::uint16_t> lockMaskCombinations() const;
#endif

    QList<HotkeyManager::HotkeyBinding> m_pendingBindings;
    bool m_portalActive = false;

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
    bool m_portalSignalsConnected = false;
    bool m_sessionClosedConnected = false;
    bool m_bindRequested = false;
    bool m_kdeShortcuts = false;
    bool m_portalLost = false;
    int m_registerAttempts = 0;
    QDBusServiceWatcher* m_portalWatcher = nullptr;
    quint64 m_generation = 0;
    quint64 m_requestCounter = 0;
    QString m_sessionHandle;
    QString m_pendingCreateRequestPath;
    QString m_pendingBindRequestPath;
    QString m_pendingListRequestPath;
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
    bool m_x11Active = false;
    bool m_xcbFilterInstalled = false;
    xcb_connection_t* m_xcbConnection = nullptr;
    xcb_key_symbols_t* m_xcbKeySymbols = nullptr;
    std::uint32_t m_xcbRootWindow = 0;
    std::uint16_t m_xcbAltMask = 0x08;
    std::uint16_t m_xcbNumLockMask = 0x10;
    std::uint16_t m_xcbSuperMask = 0x40;
    QList<GrabbedXcbKey> m_grabbedKeys;
#endif
};

}

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
Q_DECLARE_METATYPE(fragman::PortalShortcut)
Q_DECLARE_METATYPE(QList<fragman::PortalShortcut>)
#endif
