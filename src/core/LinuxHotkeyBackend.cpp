#include "core/LinuxHotkeyBackend.h"
#include "core/LinuxDesktopIntegration.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QTimer>
#include <QUuid>
#include <spdlog/spdlog.h>

#include <array>
#include <cstdlib>

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
#include <qguiapplication_platform.h>
#include <xcb/xcb.h>
#include <xcb/xcb_keysyms.h>
#include <X11/keysym.h>
#endif

namespace fragman {

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
QDBusArgument& operator<<(QDBusArgument& arg, const PortalShortcut& shortcut)
{
    arg.beginStructure();
    arg << shortcut.id << shortcut.properties;
    arg.endStructure();
    return arg;
}

const QDBusArgument& operator>>(const QDBusArgument& arg, PortalShortcut& shortcut)
{
    arg.beginStructure();
    arg >> shortcut.id >> shortcut.properties;
    arg.endStructure();
    return arg;
}
#endif

namespace {

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
constexpr const char* kPortalService = "org.freedesktop.portal.Desktop";
constexpr const char* kPortalPath = "/org/freedesktop/portal/desktop";
constexpr const char* kGlobalShortcutsIface = "org.freedesktop.portal.GlobalShortcuts";
constexpr const char* kRequestIface = "org.freedesktop.portal.Request";
constexpr const char* kSessionIface = "org.freedesktop.portal.Session";
constexpr int kConfigureTimeoutMs = 2000;
constexpr int kMaxRegisterAttempts = 5;
constexpr int kRegisterRetryMs = 1000;

constexpr std::array<HotkeyManager::HotkeyAction, HotkeyManager::kActionCount> kAllActions{{
    HotkeyManager::HotkeyAction::SaveReplay,
    HotkeyManager::HotkeyAction::ToggleReplay,
    HotkeyManager::HotkeyAction::ToggleRecording,
    HotkeyManager::HotkeyAction::CaptureFullscreen,
    HotkeyManager::HotkeyAction::CaptureRegion,
    HotkeyManager::HotkeyAction::AddBookmark,
    HotkeyManager::HotkeyAction::SaveLongReplay,
    HotkeyManager::HotkeyAction::EditScreenshot,
}};

void ensurePortalMetaTypesRegistered()
{
    static bool registered = false;
    if (!registered) {
        qDBusRegisterMetaType<PortalShortcut>();
        qDBusRegisterMetaType<QList<PortalShortcut>>();
        registered = true;
    }
}

bool actionFromShortcutId(const QString& id, HotkeyManager::HotkeyAction* outAction)
{
    for (const auto action : kAllActions) {
        if (HotkeyManager::configKeyForAction(action) == id) {
            if (outAction) {
                *outAction = action;
            }
            return true;
        }
    }
    return false;
}

QString sanitizeBusSender(const QString& baseService)
{
    QString s = baseService;
    if (s.startsWith(QLatin1Char(':'))) {
        s.remove(0, 1);
    }
    s.replace(QLatin1Char('.'), QLatin1Char('_'));
    return s;
}

QString extractSessionHandle(const QVariant& value)
{
    if (value.canConvert<QDBusObjectPath>()) {
        const QString p = value.value<QDBusObjectPath>().path();
        if (!p.isEmpty()) {
            return p;
        }
    }
    return value.toString();
}

QMap<HotkeyManager::HotkeyAction, QString> parsePortalShortcutsVariant(const QVariant& raw)
{
    QMap<HotkeyManager::HotkeyAction, QString> out;
    if (raw.canConvert<QDBusArgument>()) {
        const QDBusArgument arg = raw.value<QDBusArgument>();
        if (arg.currentType() == QDBusArgument::ArrayType) {
            arg.beginArray();
            while (!arg.atEnd()) {
                QString id;
                QVariantMap props;
                arg.beginStructure();
                arg >> id >> props;
                arg.endStructure();
                HotkeyManager::HotkeyAction action{};
                if (actionFromShortcutId(id, &action)) {
                    out.insert(action, props.value(QStringLiteral("trigger_description")).toString());
                }
            }
            arg.endArray();
            return out;
        }
    }

    if (raw.canConvert<QList<PortalShortcut>>()) {
        const auto list = raw.value<QList<PortalShortcut>>();
        for (const PortalShortcut& shortcut : list) {
            HotkeyManager::HotkeyAction action{};
            if (actionFromShortcutId(shortcut.id, &action)) {
                out.insert(action, shortcut.properties.value(QStringLiteral("trigger_description")).toString());
            }
        }
    }
    return out;
}
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
xcb_keysym_t keysymForBinding(const HotkeyManager::HotkeyBinding& binding)
{
    if (!binding.valid || binding.isMouseButton || binding.sequence.isEmpty()) {
        return XCB_NO_SYMBOL;
    }

    const int plusIdx = binding.sequence.lastIndexOf(QLatin1Char('+'));
    const QString key = (plusIdx >= 0) ? binding.sequence.mid(plusIdx + 1) : binding.sequence;

    if (key.size() == 1) {
        const ushort ch = key.at(0).unicode();
        if (ch >= 'A' && ch <= 'Z') {
            return static_cast<xcb_keysym_t>(XK_a + (ch - 'A'));
        }
        if (ch >= '0' && ch <= '9') {
            return static_cast<xcb_keysym_t>(XK_0 + (ch - '0'));
        }
    }

    if (key.startsWith(QLatin1Char('F')) && key.size() <= 3) {
        bool ok = false;
        const int fNum = key.mid(1).toInt(&ok);
        if (ok && fNum >= 1 && fNum <= 24) {
            return static_cast<xcb_keysym_t>(XK_F1 + (fNum - 1));
        }
    }

    if (key.startsWith(QStringLiteral("Num")) && key.size() == 4) {
        const ushort d = key.at(3).unicode();
        if (d >= '0' && d <= '9') {
            return static_cast<xcb_keysym_t>(XK_KP_0 + (d - '0'));
        }
    }

    if (key == QStringLiteral("NumAdd")) return XK_KP_Add;
    if (key == QStringLiteral("NumSub")) return XK_KP_Subtract;
    if (key == QStringLiteral("NumMul")) return XK_KP_Multiply;
    if (key == QStringLiteral("NumDiv")) return XK_KP_Divide;
    if (key == QStringLiteral("NumDec")) return XK_KP_Decimal;
    if (key == QStringLiteral("Print")) return XK_Print;
    if (key == QStringLiteral("Space")) return XK_space;
    if (key == QStringLiteral("Tab")) return XK_Tab;
    if (key == QStringLiteral("Enter")) return XK_Return;
    if (key == QStringLiteral("Backspace")) return XK_BackSpace;
    if (key == QStringLiteral("Esc")) return XK_Escape;
    if (key == QStringLiteral("Insert")) return XK_Insert;
    if (key == QStringLiteral("Delete")) return XK_Delete;
    if (key == QStringLiteral("Home")) return XK_Home;
    if (key == QStringLiteral("End")) return XK_End;
    if (key == QStringLiteral("PageUp")) return XK_Prior;
    if (key == QStringLiteral("PageDown")) return XK_Next;
    if (key == QStringLiteral("Left")) return XK_Left;
    if (key == QStringLiteral("Up")) return XK_Up;
    if (key == QStringLiteral("Right")) return XK_Right;
    if (key == QStringLiteral("Down")) return XK_Down;
    if (key == QStringLiteral("Pause")) return XK_Pause;
    if (key == QStringLiteral("CapsLock")) return XK_Caps_Lock;
    if (key == QStringLiteral("ScrollLock")) return XK_Scroll_Lock;
    if (key == QStringLiteral("NumLock")) return XK_Num_Lock;
    if (key == QStringLiteral("Menu")) return XK_Menu;
    if (key == QStringLiteral("Semicolon")) return XK_semicolon;
    if (key == QStringLiteral("Equals")) return XK_equal;
    if (key == QStringLiteral("Comma")) return XK_comma;
    if (key == QStringLiteral("Minus")) return XK_minus;
    if (key == QStringLiteral("Period")) return XK_period;
    if (key == QStringLiteral("Slash")) return XK_slash;
    if (key == QStringLiteral("Grave")) return XK_grave;
    if (key == QStringLiteral("BracketLeft")) return XK_bracketleft;
    if (key == QStringLiteral("Backslash")) return XK_backslash;
    if (key == QStringLiteral("BracketRight")) return XK_bracketright;
    if (key == QStringLiteral("Quote")) return XK_apostrophe;
    if (key == QStringLiteral("Oem102")) return XK_less;
    return XCB_NO_SYMBOL;
}

std::uint16_t modifierMaskForKeysym(xcb_connection_t* conn,
                                    xcb_key_symbols_t* keySyms,
                                    const xcb_get_modifier_mapping_reply_t* modMap,
                                    xcb_keysym_t targetSym,
                                    std::uint16_t fallback)
{
    if (!conn || !keySyms || !modMap) {
        return fallback;
    }

    xcb_keycode_t* targetCodes = xcb_key_symbols_get_keycode(keySyms, targetSym);
    if (!targetCodes) {
        return fallback;
    }

    const xcb_keycode_t* mapCodes = xcb_get_modifier_mapping_keycodes(modMap);
    const int keysPerMod = modMap->keycodes_per_modifier;
    std::uint16_t result = 0;

    for (int modIdx = 0; modIdx < 8 && result == 0; ++modIdx) {
        for (int k = 0; k < keysPerMod && result == 0; ++k) {
            const xcb_keycode_t mapCode = mapCodes[modIdx * keysPerMod + k];
            if (mapCode == XCB_NO_SYMBOL) {
                continue;
            }
            for (int t = 0; targetCodes[t] != XCB_NO_SYMBOL; ++t) {
                if (targetCodes[t] == mapCode) {
                    result = static_cast<std::uint16_t>(1u << modIdx);
                    break;
                }
            }
        }
    }

    std::free(targetCodes);
    return result != 0 ? result : fallback;
}
#endif

}

LinuxHotkeyBackend::LinuxHotkeyBackend(QObject* parent)
    : QObject(parent)
{
}

LinuxHotkeyBackend::~LinuxHotkeyBackend()
{
    shutdown();
}

bool LinuxHotkeyBackend::initialize(const QList<HotkeyManager::HotkeyBinding>& bindings)
{
    shutdown();
    m_pendingBindings = bindings;

    const QString platform = qGuiApp ? qGuiApp->platformName().toLower() : QString();
    if (platform.isEmpty() || platform == QStringLiteral("offscreen") || platform == QStringLiteral("minimal")) {
        return false;
    }

    if (platform.startsWith(QStringLiteral("wayland"))) {
#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
        initializePortal(bindings);
#endif
        return false;
    }

    if (platform == QStringLiteral("xcb")) {
#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
        return initializeX11(bindings);
#endif
    }

    return false;
}

void LinuxHotkeyBackend::shutdown()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
    shutdownPortal();
#endif
#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
    shutdownX11();
#endif
    m_pendingBindings.clear();
}

void LinuxHotkeyBackend::updateBindings(const QList<HotkeyManager::HotkeyBinding>& bindings)
{
    m_pendingBindings = bindings;

#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
    if (m_x11Active) {
        ungrabXcbKeys();
        grabXcbKeys(bindings);
        return;
    }
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
    if (m_portalActive && !m_bindRequested) {
        bindPortalShortcuts(bindings);
    }
#endif
}

bool LinuxHotkeyBackend::openConfigureDialog()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
    if (!m_portalActive || m_sessionHandle.isEmpty()) {
        return false;
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return false;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        QLatin1String(kPortalService),
        QLatin1String(kPortalPath),
        QLatin1String(kGlobalShortcutsIface),
        QStringLiteral("ConfigureShortcuts"));
    msg << QDBusObjectPath(m_sessionHandle)
        << QString()
        << QVariantMap{};

    const QDBusMessage reply = bus.call(msg, QDBus::Block, kConfigureTimeoutMs);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        spdlog::warn("GlobalShortcuts ConfigureShortcuts failed: {}", reply.errorMessage().toStdString());
        return false;
    }
    return true;
#else
    return false;
#endif
}

bool LinuxHotkeyBackend::isPortalActive() const
{
    return m_portalActive;
}

bool LinuxHotkeyBackend::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result)
{
    (void)result;
#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
    if (!m_x11Active || !message || eventType != "xcb_generic_event_t") {
        return false;
    }

    auto* event = static_cast<xcb_generic_event_t*>(message);
    if ((event->response_type & ~0x80) != XCB_KEY_PRESS) {
        return false;
    }

    auto* kp = reinterpret_cast<xcb_key_press_event_t*>(event);
    const std::uint16_t relevantMask = static_cast<std::uint16_t>(
        XCB_MOD_MASK_SHIFT | XCB_MOD_MASK_CONTROL | m_xcbAltMask | m_xcbSuperMask);
    const std::uint16_t state = static_cast<std::uint16_t>(kp->state & relevantMask);

    for (const GrabbedXcbKey& grabbed : m_grabbedKeys) {
        if (grabbed.keycode == kp->detail && grabbed.baseModifiers == state) {
            emit actionTriggered(grabbed.action);
            return true;
        }
    }
#else
    (void)eventType;
    (void)message;
#endif
    return false;
}

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
void LinuxHotkeyBackend::setPortalActive(bool active)
{
    if (m_portalActive == active) {
        return;
    }
    m_portalActive = active;
    emit portalStateChanged(active);
}

QString LinuxHotkeyBackend::nextRequestToken()
{
    const QString suffix = QUuid::createUuid().toString(QUuid::Id128).left(8);
    return QStringLiteral("fragman_%1_%2").arg(++m_requestCounter).arg(suffix);
}

QString LinuxHotkeyBackend::expectedRequestPath(const QString& token) const
{
    const QString sender = sanitizeBusSender(QDBusConnection::sessionBus().baseService());
    if (sender.isEmpty()) {
        return {};
    }
    return QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
}

void LinuxHotkeyBackend::disconnectRequestSignal(QString& pathSlot, const char* slotSignature)
{
    if (pathSlot.isEmpty()) {
        return;
    }
    QDBusConnection::sessionBus().disconnect(
        QLatin1String(kPortalService),
        pathSlot,
        QLatin1String(kRequestIface),
        QStringLiteral("Response"),
        this,
        slotSignature);
    pathSlot.clear();
}

void LinuxHotkeyBackend::initializePortal(const QList<HotkeyManager::HotkeyBinding>& bindings)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        spdlog::warn("GlobalShortcuts portal unavailable: D-Bus session bus not connected");
        return;
    }

    ensurePortalMetaTypesRegistered();
    m_pendingBindings = bindings;
    m_bindRequested = false;

    if (!m_portalSignalsConnected) {
        const bool activatedOk = bus.connect(
            QLatin1String(kPortalService),
            QLatin1String(kPortalPath),
            QLatin1String(kGlobalShortcutsIface),
            QStringLiteral("Activated"),
            this,
            SLOT(onPortalActivated(QDBusObjectPath,QString,qulonglong,QVariantMap)));
        if (!activatedOk) {
            spdlog::warn("GlobalShortcuts failed to connect Activated signal");
        }

        const bool changedOk = bus.connect(
            QLatin1String(kPortalService),
            QLatin1String(kPortalPath),
            QLatin1String(kGlobalShortcutsIface),
            QStringLiteral("ShortcutsChanged"),
            this,
            SLOT(onPortalShortcutsChanged(QDBusObjectPath,QList<fragman::PortalShortcut>)));
        if (!changedOk) {
            spdlog::warn("GlobalShortcuts failed to connect ShortcutsChanged signal");
        }
        m_portalSignalsConnected = activatedOk || changedOk;
    }

    if (!m_portalWatcher) {
        m_portalWatcher = new QDBusServiceWatcher(
            QLatin1String(kPortalService), bus, QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(m_portalWatcher, &QDBusServiceWatcher::serviceOwnerChanged,
                this, &LinuxHotkeyBackend::onPortalOwnerChanged);
    }

    m_portalLost = false;
    m_registerAttempts = 0;
    createPortalSession();
}

void LinuxHotkeyBackend::schedulePortalSession(int delayMs)
{
    const quint64 generation = m_generation;
    QTimer::singleShot(delayMs, this, [this, generation]() {
        if (generation == m_generation) {
            createPortalSession();
        }
    });
}

void LinuxHotkeyBackend::createPortalSession()
{
    if (!registerPortalAppId()) {
        if (++m_registerAttempts < kMaxRegisterAttempts) {
            schedulePortalSession(kRegisterRetryMs);
        } else {
            spdlog::warn("GlobalShortcuts unavailable: the portal does not accept app id '{}'",
                         desktopAppId().toStdString());
        }
        return;
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString handleToken = nextRequestToken();
    const QString sessionToken = nextRequestToken();
    const QString expectedPath = expectedRequestPath(handleToken);
    if (!expectedPath.isEmpty()) {
        disconnectRequestSignal(m_pendingCreateRequestPath, SLOT(onCreateSessionResponse(uint,QVariantMap)));
        m_pendingCreateRequestPath = expectedPath;
        bus.connect(
            QLatin1String(kPortalService),
            m_pendingCreateRequestPath,
            QLatin1String(kRequestIface),
            QStringLiteral("Response"),
            this,
            SLOT(onCreateSessionResponse(uint,QVariantMap)));
    }

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), handleToken);
    options.insert(QStringLiteral("session_handle_token"), sessionToken);

    QDBusMessage msg = QDBusMessage::createMethodCall(
        QLatin1String(kPortalService),
        QLatin1String(kPortalPath),
        QLatin1String(kGlobalShortcutsIface),
        QStringLiteral("CreateSession"));
    msg << options;

    const quint64 generation = m_generation;
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, generation](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        if (generation != m_generation) {
            return;
        }
        const QDBusPendingReply<QDBusObjectPath> reply = *w;
        if (reply.isError()) {
            spdlog::warn("GlobalShortcuts CreateSession failed: {}", reply.error().message().toStdString());
            disconnectRequestSignal(m_pendingCreateRequestPath, SLOT(onCreateSessionResponse(uint,QVariantMap)));
            return;
        }
        const QString actualPath = reply.value().path();
        if (!actualPath.isEmpty() && actualPath != m_pendingCreateRequestPath) {
            disconnectRequestSignal(m_pendingCreateRequestPath, SLOT(onCreateSessionResponse(uint,QVariantMap)));
            m_pendingCreateRequestPath = actualPath;
            QDBusConnection::sessionBus().connect(
                QLatin1String(kPortalService),
                m_pendingCreateRequestPath,
                QLatin1String(kRequestIface),
                QStringLiteral("Response"),
                this,
                SLOT(onCreateSessionResponse(uint,QVariantMap)));
        }
    });
}

void LinuxHotkeyBackend::shutdownPortal()
{
    ++m_generation;
    m_portalLost = false;
    delete m_portalWatcher;
    m_portalWatcher = nullptr;
    QDBusConnection bus = QDBusConnection::sessionBus();

    disconnectRequestSignal(m_pendingCreateRequestPath, SLOT(onCreateSessionResponse(uint,QVariantMap)));
    disconnectRequestSignal(m_pendingBindRequestPath, SLOT(onBindShortcutsResponse(uint,QVariantMap)));
    disconnectRequestSignal(m_pendingListRequestPath, SLOT(onListShortcutsResponse(uint,QVariantMap)));

    if (m_sessionClosedConnected && !m_sessionHandle.isEmpty()) {
        bus.disconnect(
            QLatin1String(kPortalService),
            m_sessionHandle,
            QLatin1String(kSessionIface),
            QStringLiteral("Closed"),
            this,
            SLOT(onPortalSessionClosed(QVariantMap)));
        m_sessionClosedConnected = false;
    }

    if (m_portalSignalsConnected) {
        bus.disconnect(
            QLatin1String(kPortalService),
            QLatin1String(kPortalPath),
            QLatin1String(kGlobalShortcutsIface),
            QStringLiteral("Activated"),
            this,
            SLOT(onPortalActivated(QDBusObjectPath,QString,qulonglong,QVariantMap)));
        bus.disconnect(
            QLatin1String(kPortalService),
            QLatin1String(kPortalPath),
            QLatin1String(kGlobalShortcutsIface),
            QStringLiteral("ShortcutsChanged"),
            this,
            SLOT(onPortalShortcutsChanged(QDBusObjectPath,QList<fragman::PortalShortcut>)));
        m_portalSignalsConnected = false;
    }

    if (!m_sessionHandle.isEmpty() && bus.isConnected()) {
        QDBusMessage closeMsg = QDBusMessage::createMethodCall(
            QLatin1String(kPortalService),
            m_sessionHandle,
            QLatin1String(kSessionIface),
            QStringLiteral("Close"));
        bus.send(closeMsg);
    }

    m_sessionHandle.clear();
    m_bindRequested = false;
    setPortalActive(false);
}

void LinuxHotkeyBackend::onCreateSessionResponse(uint response, const QVariantMap& results)
{
    disconnectRequestSignal(m_pendingCreateRequestPath, SLOT(onCreateSessionResponse(uint,QVariantMap)));

    if (response != 0) {
        spdlog::warn("GlobalShortcuts CreateSession response rejected: {}", response);
        setPortalActive(false);
        return;
    }

    const QString handle = extractSessionHandle(results.value(QStringLiteral("session_handle")));
    if (handle.isEmpty()) {
        spdlog::warn("GlobalShortcuts CreateSession returned empty session_handle");
        setPortalActive(false);
        return;
    }

    m_sessionHandle = handle;
    m_sessionClosedConnected = QDBusConnection::sessionBus().connect(
        QLatin1String(kPortalService),
        m_sessionHandle,
        QLatin1String(kSessionIface),
        QStringLiteral("Closed"),
        this,
        SLOT(onPortalSessionClosed(QVariantMap)));

    setPortalActive(true);
    bindPortalShortcuts(m_pendingBindings);
}

void LinuxHotkeyBackend::bindPortalShortcuts(const QList<HotkeyManager::HotkeyBinding>& bindings)
{
    if (!m_portalActive || m_sessionHandle.isEmpty() || m_bindRequested) {
        return;
    }
    m_bindRequested = true;

    QDBusConnection bus = QDBusConnection::sessionBus();
    QList<PortalShortcut> shortcuts;
    shortcuts.reserve(static_cast<qsizetype>(kAllActions.size()));

    for (const HotkeyManager::HotkeyAction action : kAllActions) {
        PortalShortcut entry;
        entry.id = HotkeyManager::configKeyForAction(action);
        entry.properties.insert(QStringLiteral("description"), HotkeyManager::actionDisplayName(action));

        for (const HotkeyManager::HotkeyBinding& b : bindings) {
            if (b.action == action) {
                const QString preferred = HotkeyManager::toXdgPreferredTrigger(b);
                if (!preferred.isEmpty()) {
                    entry.properties.insert(QStringLiteral("preferred_trigger"), preferred);
                }
                break;
            }
        }
        shortcuts.append(entry);
    }

    const QString handleToken = nextRequestToken();
    const QString expectedPath = expectedRequestPath(handleToken);
    if (!expectedPath.isEmpty()) {
        disconnectRequestSignal(m_pendingBindRequestPath, SLOT(onBindShortcutsResponse(uint,QVariantMap)));
        m_pendingBindRequestPath = expectedPath;
        bus.connect(
            QLatin1String(kPortalService),
            m_pendingBindRequestPath,
            QLatin1String(kRequestIface),
            QStringLiteral("Response"),
            this,
            SLOT(onBindShortcutsResponse(uint,QVariantMap)));
    }

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), handleToken);

    QDBusMessage msg = QDBusMessage::createMethodCall(
        QLatin1String(kPortalService),
        QLatin1String(kPortalPath),
        QLatin1String(kGlobalShortcutsIface),
        QStringLiteral("BindShortcuts"));
    msg << QDBusObjectPath(m_sessionHandle)
        << QVariant::fromValue(shortcuts)
        << QString()
        << options;

    const quint64 generation = m_generation;
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, generation](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        if (generation != m_generation) {
            return;
        }
        const QDBusPendingReply<QDBusObjectPath> reply = *w;
        if (reply.isError()) {
            spdlog::warn("GlobalShortcuts BindShortcuts failed: {}", reply.error().message().toStdString());
            disconnectRequestSignal(m_pendingBindRequestPath, SLOT(onBindShortcutsResponse(uint,QVariantMap)));
            listPortalShortcuts();
            return;
        }
        const QString actualPath = reply.value().path();
        if (!actualPath.isEmpty() && actualPath != m_pendingBindRequestPath) {
            disconnectRequestSignal(m_pendingBindRequestPath, SLOT(onBindShortcutsResponse(uint,QVariantMap)));
            m_pendingBindRequestPath = actualPath;
            QDBusConnection::sessionBus().connect(
                QLatin1String(kPortalService),
                m_pendingBindRequestPath,
                QLatin1String(kRequestIface),
                QStringLiteral("Response"),
                this,
                SLOT(onBindShortcutsResponse(uint,QVariantMap)));
        }
    });
}

void LinuxHotkeyBackend::onBindShortcutsResponse(uint response, const QVariantMap& results)
{
    disconnectRequestSignal(m_pendingBindRequestPath, SLOT(onBindShortcutsResponse(uint,QVariantMap)));

    if (response == 0) {
        const auto synced = parsePortalShortcutsVariant(results.value(QStringLiteral("shortcuts")));
        if (!synced.isEmpty()) {
            emit portalBindingsSynced(synced);
            return;
        }
    } else {
        spdlog::warn("GlobalShortcuts BindShortcuts response code: {}", response);
    }

    listPortalShortcuts();
}

void LinuxHotkeyBackend::listPortalShortcuts()
{
    if (!m_portalActive || m_sessionHandle.isEmpty()) {
        return;
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString handleToken = nextRequestToken();
    const QString expectedPath = expectedRequestPath(handleToken);
    if (!expectedPath.isEmpty()) {
        disconnectRequestSignal(m_pendingListRequestPath, SLOT(onListShortcutsResponse(uint,QVariantMap)));
        m_pendingListRequestPath = expectedPath;
        bus.connect(
            QLatin1String(kPortalService),
            m_pendingListRequestPath,
            QLatin1String(kRequestIface),
            QStringLiteral("Response"),
            this,
            SLOT(onListShortcutsResponse(uint,QVariantMap)));
    }

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), handleToken);

    QDBusMessage msg = QDBusMessage::createMethodCall(
        QLatin1String(kPortalService),
        QLatin1String(kPortalPath),
        QLatin1String(kGlobalShortcutsIface),
        QStringLiteral("ListShortcuts"));
    msg << QDBusObjectPath(m_sessionHandle)
        << options;

    const quint64 generation = m_generation;
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, generation](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        if (generation != m_generation) {
            return;
        }
        const QDBusPendingReply<QDBusObjectPath> reply = *w;
        if (reply.isError()) {
            spdlog::warn("GlobalShortcuts ListShortcuts failed: {}", reply.error().message().toStdString());
            disconnectRequestSignal(m_pendingListRequestPath, SLOT(onListShortcutsResponse(uint,QVariantMap)));
            return;
        }
        const QString actualPath = reply.value().path();
        if (!actualPath.isEmpty() && actualPath != m_pendingListRequestPath) {
            disconnectRequestSignal(m_pendingListRequestPath, SLOT(onListShortcutsResponse(uint,QVariantMap)));
            m_pendingListRequestPath = actualPath;
            QDBusConnection::sessionBus().connect(
                QLatin1String(kPortalService),
                m_pendingListRequestPath,
                QLatin1String(kRequestIface),
                QStringLiteral("Response"),
                this,
                SLOT(onListShortcutsResponse(uint,QVariantMap)));
        }
    });
}

void LinuxHotkeyBackend::onListShortcutsResponse(uint response, const QVariantMap& results)
{
    disconnectRequestSignal(m_pendingListRequestPath, SLOT(onListShortcutsResponse(uint,QVariantMap)));
    if (response != 0) {
        spdlog::warn("GlobalShortcuts ListShortcuts response code: {}", response);
        return;
    }

    const auto synced = parsePortalShortcutsVariant(results.value(QStringLiteral("shortcuts")));
    if (!synced.isEmpty()) {
        emit portalBindingsSynced(synced);
    }
}

void LinuxHotkeyBackend::onPortalSessionClosed(const QVariantMap& details)
{
    (void)details;
    m_sessionClosedConnected = false;
    m_sessionHandle.clear();
    m_bindRequested = false;
    setPortalActive(false);
}

void LinuxHotkeyBackend::onPortalOwnerChanged(const QString& service, const QString& oldOwner, const QString& newOwner)
{
    (void)service;
    if (!oldOwner.isEmpty()) {
        ++m_generation;
        disconnectRequestSignal(m_pendingCreateRequestPath, SLOT(onCreateSessionResponse(uint,QVariantMap)));
        disconnectRequestSignal(m_pendingBindRequestPath, SLOT(onBindShortcutsResponse(uint,QVariantMap)));
        disconnectRequestSignal(m_pendingListRequestPath, SLOT(onListShortcutsResponse(uint,QVariantMap)));
        if (m_sessionClosedConnected) {
            QDBusConnection::sessionBus().disconnect(
                QLatin1String(kPortalService),
                m_sessionHandle,
                QLatin1String(kSessionIface),
                QStringLiteral("Closed"),
                this,
                SLOT(onPortalSessionClosed(QVariantMap)));
        }
        onPortalSessionClosed({});
        m_portalLost = true;
    }
    if (m_portalLost && !newOwner.isEmpty()) {
        spdlog::info("Desktop portal restarted; restoring global shortcuts");
        m_portalLost = false;
        m_registerAttempts = 0;
        schedulePortalSession(0);
    }
}

void LinuxHotkeyBackend::onPortalActivated(const QDBusObjectPath& sessionHandle,
                                           const QString& shortcutId,
                                           qulonglong timestamp,
                                           const QVariantMap& options)
{
    (void)timestamp;
    (void)options;
    if (!m_portalActive || sessionHandle.path() != m_sessionHandle) {
        return;
    }

    HotkeyManager::HotkeyAction action{};
    if (actionFromShortcutId(shortcutId, &action)) {
        emit actionTriggered(action);
    }
}

void LinuxHotkeyBackend::onPortalShortcutsChanged(const QDBusObjectPath& sessionHandle,
                                                  const QList<PortalShortcut>& shortcuts)
{
    if (!m_portalActive || sessionHandle.path() != m_sessionHandle) {
        return;
    }

    QMap<HotkeyManager::HotkeyAction, QString> synced;
    for (const PortalShortcut& shortcut : shortcuts) {
        HotkeyManager::HotkeyAction action{};
        if (actionFromShortcutId(shortcut.id, &action)) {
            synced.insert(action, shortcut.properties.value(QStringLiteral("trigger_description")).toString());
        }
    }
    if (!synced.isEmpty()) {
        emit portalBindingsSynced(synced);
    }
}
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
bool LinuxHotkeyBackend::initializeX11(const QList<HotkeyManager::HotkeyBinding>& bindings)
{
    auto* x11App = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    if (!x11App) {
        return false;
    }

    m_xcbConnection = x11App->connection();
    if (!m_xcbConnection) {
        return false;
    }

    const xcb_setup_t* setup = xcb_get_setup(m_xcbConnection);
    if (!setup) {
        m_xcbConnection = nullptr;
        return false;
    }

    const xcb_screen_iterator_t iter = xcb_setup_roots_iterator(setup);
    if (!iter.data) {
        m_xcbConnection = nullptr;
        return false;
    }

    m_xcbRootWindow = iter.data->root;
    m_xcbKeySymbols = xcb_key_symbols_alloc(m_xcbConnection);
    if (!m_xcbKeySymbols) {
        m_xcbConnection = nullptr;
        m_xcbRootWindow = 0;
        return false;
    }

    detectXcbModifierMasks();
    m_x11Active = true;

    if (QCoreApplication::instance()) {
        QCoreApplication::instance()->installNativeEventFilter(this);
        m_xcbFilterInstalled = true;
    }

    grabXcbKeys(bindings);
    return true;
}

void LinuxHotkeyBackend::shutdownX11()
{
    if (m_xcbFilterInstalled && QCoreApplication::instance()) {
        QCoreApplication::instance()->removeNativeEventFilter(this);
        m_xcbFilterInstalled = false;
    }

    if (m_xcbConnection) {
        ungrabXcbKeys();
    }

    if (m_xcbKeySymbols) {
        xcb_key_symbols_free(m_xcbKeySymbols);
        m_xcbKeySymbols = nullptr;
    }

    m_xcbConnection = nullptr;
    m_xcbRootWindow = 0;
    m_x11Active = false;
}

void LinuxHotkeyBackend::detectXcbModifierMasks()
{
    m_xcbAltMask = XCB_MOD_MASK_1;
    m_xcbNumLockMask = XCB_MOD_MASK_2;
    m_xcbSuperMask = XCB_MOD_MASK_4;

    if (!m_xcbConnection || !m_xcbKeySymbols) {
        return;
    }

    const xcb_get_modifier_mapping_cookie_t cookie = xcb_get_modifier_mapping(m_xcbConnection);
    xcb_get_modifier_mapping_reply_t* modMap = xcb_get_modifier_mapping_reply(m_xcbConnection, cookie, nullptr);
    if (!modMap) {
        return;
    }

    m_xcbAltMask = modifierMaskForKeysym(m_xcbConnection, m_xcbKeySymbols, modMap, XK_Alt_L, XCB_MOD_MASK_1);
    m_xcbNumLockMask = modifierMaskForKeysym(m_xcbConnection, m_xcbKeySymbols, modMap, XK_Num_Lock, XCB_MOD_MASK_2);
    m_xcbSuperMask = modifierMaskForKeysym(m_xcbConnection, m_xcbKeySymbols, modMap, XK_Super_L, XCB_MOD_MASK_4);

    std::free(modMap);
}

QList<std::uint16_t> LinuxHotkeyBackend::lockMaskCombinations() const
{
    QList<std::uint16_t> masks;
    masks.append(0);
    masks.append(XCB_MOD_MASK_LOCK);
    if (m_xcbNumLockMask != 0 && m_xcbNumLockMask != XCB_MOD_MASK_LOCK) {
        masks.append(m_xcbNumLockMask);
        masks.append(static_cast<std::uint16_t>(XCB_MOD_MASK_LOCK | m_xcbNumLockMask));
    }
    return masks;
}

void LinuxHotkeyBackend::grabXcbKeys(const QList<HotkeyManager::HotkeyBinding>& bindings)
{
    if (!m_xcbConnection || !m_xcbKeySymbols || m_xcbRootWindow == 0) {
        return;
    }

    const QList<std::uint16_t> lockMasks = lockMaskCombinations();

    for (const HotkeyManager::HotkeyBinding& b : bindings) {
        if (!b.valid || b.conflicted || b.isMouseButton) {
            continue;
        }

        const xcb_keysym_t keysym = keysymForBinding(b);
        if (keysym == XCB_NO_SYMBOL) {
            continue;
        }

        xcb_keycode_t* keycodes = xcb_key_symbols_get_keycode(m_xcbKeySymbols, keysym);
        if (!keycodes) {
            continue;
        }

        std::uint16_t baseMods = 0;
        if (b.modifiers & HotkeyManager::ModShift) baseMods |= XCB_MOD_MASK_SHIFT;
        if (b.modifiers & HotkeyManager::ModCtrl) baseMods |= XCB_MOD_MASK_CONTROL;
        if (b.modifiers & HotkeyManager::ModAlt) baseMods |= m_xcbAltMask;
        if (b.modifiers & HotkeyManager::ModWin) baseMods |= m_xcbSuperMask;

        for (int i = 0; keycodes[i] != XCB_NO_SYMBOL; ++i) {
            const xcb_keycode_t kc = keycodes[i];
            for (const std::uint16_t lockMask : lockMasks) {
                xcb_grab_key(
                    m_xcbConnection,
                    1,
                    m_xcbRootWindow,
                    static_cast<std::uint16_t>(baseMods | lockMask),
                    kc,
                    XCB_GRAB_MODE_ASYNC,
                    XCB_GRAB_MODE_ASYNC);
            }
            m_grabbedKeys.append(GrabbedXcbKey{b.action, kc, baseMods});
        }

        std::free(keycodes);
    }

    xcb_flush(m_xcbConnection);
}

void LinuxHotkeyBackend::ungrabXcbKeys()
{
    if (!m_xcbConnection || m_xcbRootWindow == 0 || m_grabbedKeys.isEmpty()) {
        m_grabbedKeys.clear();
        return;
    }

    const QList<std::uint16_t> lockMasks = lockMaskCombinations();
    for (const GrabbedXcbKey& grabbed : m_grabbedKeys) {
        for (const std::uint16_t lockMask : lockMasks) {
            xcb_ungrab_key(
                m_xcbConnection,
                grabbed.keycode,
                m_xcbRootWindow,
                static_cast<std::uint16_t>(grabbed.baseModifiers | lockMask));
        }
    }

    m_grabbedKeys.clear();
    xcb_flush(m_xcbConnection);
}
#endif

}
