#include "core/KWinWindowTracker.h"
#include "capture/ObsCommon.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QScreen>
#include <QStandardPaths>

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
#include <xcb/xcb.h>
#endif

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#ifdef __linux__
#include <unistd.h>
#endif

namespace fragman {

namespace {

std::string resolveExecutablePathFromPid(std::uint32_t pid)
{
#ifdef __linux__
    if (pid == 0) {
        return {};
    }
    std::error_code ec;
    const std::filesystem::path linkPath =
        std::filesystem::path("/proc") / std::to_string(pid) / "exe";
    std::filesystem::path resolved = std::filesystem::read_symlink(linkPath, ec);
    if (ec || resolved.empty()) {
        return {};
    }
    std::string exeStr = resolved.string();
    constexpr std::string_view kDeletedSuffix = " (deleted)";
    if (exeStr.size() > kDeletedSuffix.size() &&
        exeStr.compare(exeStr.size() - kDeletedSuffix.size(), kDeletedSuffix.size(), kDeletedSuffix) == 0) {
        exeStr.resize(exeStr.size() - kDeletedSuffix.size());
    }
    return exeStr;
#else
    (void)pid;
    return {};
#endif
}

std::string extractBasename(std::string_view fullPath)
{
    const std::size_t slash = fullPath.find_last_of('/');
    if (slash == std::string_view::npos) {
        return std::string(fullPath);
    }
    return std::string(fullPath.substr(slash + 1));
}

ActiveWindowInfo buildActiveWindowInfo(
    const QString& caption,
    const QString& resourceClass,
    std::uint32_t pid,
    int width,
    int height,
    bool fullScreen)
{
    ActiveWindowInfo info;
    info.title = caption.toStdString();
    info.width = std::max(0, width);
    info.height = std::max(0, height);
    info.isFullscreen = fullScreen;
    info.processId = pid;
    info.executablePath = resolveExecutablePathFromPid(pid);
    if (!info.executablePath.empty()) {
        info.processName = extractBasename(info.executablePath);
        if (info.processName.starts_with("wine")) {
            std::ifstream file("/proc/" + std::to_string(pid) + "/cmdline", std::ios::binary);
            std::string command;
            std::getline(file, command, '\0');
            const std::string program = obs_common::windowsProgramName(command);
            if (!program.empty()) {
                info.processName = program;
            }
        }
    } else if (!resourceClass.isEmpty()) {
        info.processName = resourceClass.toStdString();
    }
    info.isLikelyGame = info.isFullscreen && !obs_common::isNonGameProcess(info.processName);
    return info;
}

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
constexpr int kKWinCallTimeoutMs = 2000;

QDBusMessage callKWinScripting(QDBusConnection& bus, const QString& method, const QVariantList& args = {})
{
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.KWin"),
        QStringLiteral("/Scripting"),
        QStringLiteral("org.kde.kwin.Scripting"),
        method);
    msg.setArguments(args);
    msg.setAutoStartService(false);
    return bus.call(msg, QDBus::Block, kKWinCallTimeoutMs);
}

QString buildKWinTrackerScript(const QString& serviceName)
{
    QString escapedService = serviceName;
    escapedService.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escapedService.replace(QLatin1Char('"'), QStringLiteral("\\\""));

    return QStringLiteral(
               "(function () {\n"
               "    var svc = \"%1\";\n"
               "    function reportWindow(w) {\n"
               "        if (!w) {\n"
               "            callDBus(svc, \"/WindowTracker\", \"org.fragman.WindowTracker\",\n"
               "                     \"onActiveWindowChanged\", \"\", \"\", \"0\", \"0\", \"0\", false);\n"
               "            return;\n"
               "        }\n"
               "        var caption = w.caption ? String(w.caption) : \"\";\n"
               "        var resClass = w.resourceClass ? String(w.resourceClass) : \"\";\n"
               "        var pid = (typeof w.pid === \"number\" && w.pid > 0) ? String(Math.floor(w.pid)) : \"0\";\n"
               "        var g = w.frameGeometry || {};\n"
               "        var width = (typeof g.width === \"number\") ? String(Math.max(0, Math.round(g.width))) : \"0\";\n"
               "        var height = (typeof g.height === \"number\") ? String(Math.max(0, Math.round(g.height))) : \"0\";\n"
               "        var fs = Boolean(w.fullScreen);\n"
               "        callDBus(svc, \"/WindowTracker\", \"org.fragman.WindowTracker\",\n"
               "                 \"onActiveWindowChanged\", caption, resClass, pid, width, height, fs);\n"
               "    }\n"
               "    var tracked = null;\n"
               "    var onChanged = function () {\n"
               "        if (tracked) {\n"
               "            reportWindow(tracked);\n"
               "        }\n"
               "    };\n"
               "    function attach(w) {\n"
               "        if (tracked === w) {\n"
               "            reportWindow(w);\n"
               "            return;\n"
               "        }\n"
               "        if (tracked) {\n"
               "            try { tracked.fullScreenChanged.disconnect(onChanged); } catch (e) {}\n"
               "            try { tracked.captionChanged.disconnect(onChanged); } catch (e) {}\n"
               "        }\n"
               "        tracked = w;\n"
               "        if (tracked) {\n"
               "            try { tracked.fullScreenChanged.connect(onChanged); } catch (e) {}\n"
               "            try { tracked.captionChanged.connect(onChanged); } catch (e) {}\n"
               "        }\n"
               "        reportWindow(tracked);\n"
               "    }\n"
               "    if (workspace.windowActivated) {\n"
               "        workspace.windowActivated.connect(attach);\n"
               "    }\n"
               "    attach(workspace.activeWindow);\n"
               "})();\n")
        .arg(escapedService);
}
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
unsigned int internXcbAtom(xcb_connection_t* conn, const char* name)
{
    if (!conn || !name) {
        return XCB_ATOM_NONE;
    }
    const xcb_intern_atom_cookie_t cookie = xcb_intern_atom(conn, 0, static_cast<uint16_t>(std::strlen(name)), name);
    xcb_intern_atom_reply_t* reply = xcb_intern_atom_reply(conn, cookie, nullptr);
    if (!reply) {
        return XCB_ATOM_NONE;
    }
    const xcb_atom_t atom = reply->atom;
    std::free(reply);
    return static_cast<unsigned int>(atom);
}

std::string readXcbStringProperty(
    xcb_connection_t* conn,
    xcb_window_t win,
    xcb_atom_t prop,
    xcb_atom_t expectedType)
{
    if (!conn || win == XCB_NONE || prop == XCB_ATOM_NONE) {
        return {};
    }
    const xcb_get_property_cookie_t cookie = xcb_get_property(conn, 0, win, prop, expectedType, 0, 1024);
    xcb_get_property_reply_t* reply = xcb_get_property_reply(conn, cookie, nullptr);
    if (!reply) {
        return {};
    }
    std::string out;
    const int len = xcb_get_property_value_length(reply);
    if (len > 0) {
        const auto* data = static_cast<const char*>(xcb_get_property_value(reply));
        out.assign(data, static_cast<std::size_t>(len));
    }
    std::free(reply);
    return out;
}
#endif

}

KWinWindowTracker::KWinWindowTracker(QObject* parent)
    : QObject(parent)
{
}

KWinWindowTracker::~KWinWindowTracker()
{
    shutdown();
}

bool KWinWindowTracker::initialize()
{
    shutdown();

    auto* guiApp = qobject_cast<QGuiApplication*>(QGuiApplication::instance());
    if (!guiApp) {
        return false;
    }

    const QString platform = guiApp->platformName().toLower();
    if (platform.startsWith(QStringLiteral("wayland"))) {
        // Other desktops keep the active window to themselves, but show the ones that run on XWayland.
        return initWaylandKWin() || initX11Fallback();
    }
    if (platform == QStringLiteral("xcb")) {
        return initX11Fallback();
    }
    return false;
}

void KWinWindowTracker::shutdown()
{
    shutdownWaylandKWin();
    shutdownX11Fallback();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_available = false;
        m_waylandMode = false;
        m_x11Mode = false;
        m_activeWindow = {};
    }
}

bool KWinWindowTracker::isAvailable() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_available;
}

ActiveWindowInfo KWinWindowTracker::activeWindow() const
{
    bool x11 = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_available) {
            return {};
        }
        if (!m_x11Mode) {
            return m_activeWindow;
        }
        x11 = true;
    }
    if (x11) {
        return queryX11ActiveWindow();
    }
    return {};
}

void KWinWindowTracker::onActiveWindowChanged(
    const QString& caption,
    const QString& resourceClass,
    const QString& pidStr,
    const QString& widthStr,
    const QString& heightStr,
    bool fullScreen)
{
    bool pidOk = false;
    const std::uint32_t pid = pidStr.toUInt(&pidOk);
    bool wOk = false;
    const int width = widthStr.toInt(&wOk);
    bool hOk = false;
    const int height = heightStr.toInt(&hOk);

    const ActiveWindowInfo info = buildActiveWindowInfo(
        caption,
        resourceClass,
        pidOk ? pid : 0U,
        wOk ? width : 0,
        hOk ? height : 0,
        fullScreen);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_activeWindow = info;
    }
    emit activeWindowChanged(info);
}

bool KWinWindowTracker::initWaylandKWin()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        spdlog::warn("KWinWindowTracker: session D-Bus is not connected.");
        return false;
    }

    const QString primaryName = QStringLiteral("org.fragman.WindowTracker");
    const QString uniqueSuffix = QStringLiteral("p%1").arg(static_cast<qulonglong>(::getpid()));
    if (bus.registerService(primaryName)) {
        m_dbusServiceName = primaryName;
        m_serviceRegistered = true;
    } else {
        const QString fallbackName = primaryName + QLatin1Char('.') + uniqueSuffix;
        if (bus.registerService(fallbackName)) {
            m_dbusServiceName = fallbackName;
            m_serviceRegistered = true;
        } else {
            spdlog::warn("KWinWindowTracker: failed to register D-Bus service name.");
            return false;
        }
    }

    if (!bus.registerObject(
            QStringLiteral("/WindowTracker"),
            this,
            QDBusConnection::ExportScriptableSlots)) {
        spdlog::warn("KWinWindowTracker: failed to register /WindowTracker D-Bus object.");
        shutdownWaylandKWin();
        return false;
    }
    m_objectRegistered = true;

    m_scriptName = QStringLiteral("fragman_window_tracker");
    if (m_dbusServiceName != primaryName) {
        m_scriptName += QLatin1Char('_') + uniqueSuffix;
    }
    QString scriptDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (scriptDir.isEmpty()) {
        scriptDir = QDir::tempPath();
    }
    m_scriptPath = scriptDir + QLatin1Char('/') + m_scriptName + QStringLiteral(".js");

    QFile scriptFile(m_scriptPath);
    if (!scriptFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        spdlog::warn("KWinWindowTracker: failed to write temporary KWin script '{}'.", m_scriptPath.toStdString());
        m_scriptPath.clear();
        shutdownWaylandKWin();
        return false;
    }
    const QByteArray scriptBytes = buildKWinTrackerScript(m_dbusServiceName).toUtf8();
    if (scriptFile.write(scriptBytes) != scriptBytes.size()) {
        scriptFile.close();
        spdlog::warn("KWinWindowTracker: short write for temporary KWin script.");
        shutdownWaylandKWin();
        return false;
    }
    scriptFile.close();

    const QDBusMessage unloadReply = callKWinScripting(bus, QStringLiteral("unloadScript"), {m_scriptName});
    if (unloadReply.type() == QDBusMessage::ErrorMessage) {
        spdlog::info("KWinWindowTracker: org.kde.KWin /Scripting unavailable.");
        shutdownWaylandKWin();
        return false;
    }

    const QDBusReply<int> loadReply =
        callKWinScripting(bus, QStringLiteral("loadScript"), {m_scriptPath, m_scriptName});
    if (!loadReply.isValid() || loadReply.value() < 0) {
        spdlog::warn(
            "KWinWindowTracker: KWin loadScript failed ({}).",
            loadReply.isValid() ? std::to_string(loadReply.value()) : loadReply.error().message().toStdString());
        shutdownWaylandKWin();
        return false;
    }
    m_scriptLoaded = true;

    const QDBusReply<void> startReply = callKWinScripting(bus, QStringLiteral("start"));
    if (!startReply.isValid()) {
        spdlog::warn("KWinWindowTracker: KWin Scripting.start failed ({}).", startReply.error().message().toStdString());
        shutdownWaylandKWin();
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_waylandMode = true;
        m_available = true;
    }
    spdlog::info("KWinWindowTracker: initialized KWin Wayland script '{}' -> '{}'.",
                 m_scriptName.toStdString(),
                 m_dbusServiceName.toStdString());
    return true;
#else
    return false;
#endif
}

void KWinWindowTracker::shutdownWaylandKWin()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (m_scriptLoaded && !m_scriptName.isEmpty() && bus.isConnected()) {
        callKWinScripting(bus, QStringLiteral("unloadScript"), {m_scriptName});
    }
    m_scriptLoaded = false;

    if (!m_scriptPath.isEmpty()) {
        QFile::remove(m_scriptPath);
        m_scriptPath.clear();
    }
    m_scriptName.clear();

    if (m_objectRegistered && bus.isConnected()) {
        bus.unregisterObject(QStringLiteral("/WindowTracker"));
    }
    m_objectRegistered = false;

    if (m_serviceRegistered && !m_dbusServiceName.isEmpty() && bus.isConnected()) {
        bus.unregisterService(m_dbusServiceName);
    }
    m_serviceRegistered = false;
    m_dbusServiceName.clear();
#endif
}

bool KWinWindowTracker::initX11Fallback()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
    int screenNum = 0;
    xcb_connection_t* conn = xcb_connect(nullptr, &screenNum);
    if (!conn || xcb_connection_has_error(conn)) {
        if (conn) {
            xcb_disconnect(conn);
        }
        return false;
    }

    const xcb_setup_t* setup = xcb_get_setup(conn);
    xcb_screen_iterator_t iter = xcb_setup_roots_iterator(setup);
    for (int i = 0; i < screenNum && iter.rem > 0; ++i) {
        xcb_screen_next(&iter);
    }
    if (iter.rem == 0 || !iter.data) {
        xcb_disconnect(conn);
        return false;
    }

    m_xcbConn = conn;
    m_xcbRootWindow = static_cast<unsigned int>(iter.data->root);
    m_atomNetActiveWindow = internXcbAtom(conn, "_NET_ACTIVE_WINDOW");
    m_atomNetWmPid = internXcbAtom(conn, "_NET_WM_PID");
    m_atomNetWmName = internXcbAtom(conn, "_NET_WM_NAME");
    m_atomUtf8String = internXcbAtom(conn, "UTF8_STRING");
    m_atomWmClass = internXcbAtom(conn, "WM_CLASS");
    m_atomNetWmState = internXcbAtom(conn, "_NET_WM_STATE");
    m_atomNetWmStateFullscreen = internXcbAtom(conn, "_NET_WM_STATE_FULLSCREEN");

    std::lock_guard<std::mutex> lock(m_mutex);
    m_x11Mode = true;
    m_available = true;
    return true;
#else
    return false;
#endif
}

void KWinWindowTracker::shutdownX11Fallback()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
    if (m_xcbConn) {
        xcb_disconnect(m_xcbConn);
        m_xcbConn = nullptr;
    }
    m_xcbRootWindow = 0;
#endif
}

ActiveWindowInfo KWinWindowTracker::queryX11ActiveWindow() const
{
#if defined(__linux__) && defined(FRAGMAN_HAS_XCB)
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_xcbConn || xcb_connection_has_error(m_xcbConn) || m_atomNetActiveWindow == XCB_ATOM_NONE) {
        return {};
    }

    const xcb_window_t root = static_cast<xcb_window_t>(m_xcbRootWindow);
    const xcb_get_property_cookie_t activeCookie = xcb_get_property(
        m_xcbConn, 0, root, static_cast<xcb_atom_t>(m_atomNetActiveWindow), XCB_ATOM_WINDOW, 0, 1);
    xcb_get_property_reply_t* activeReply = xcb_get_property_reply(m_xcbConn, activeCookie, nullptr);
    if (!activeReply) {
        return {};
    }
    xcb_window_t activeWin = XCB_NONE;
    if (xcb_get_property_value_length(activeReply) >= static_cast<int>(sizeof(xcb_window_t))) {
        std::memcpy(&activeWin, xcb_get_property_value(activeReply), sizeof(xcb_window_t));
    }
    std::free(activeReply);
    if (activeWin == XCB_NONE) {
        return {};
    }

    std::string title = readXcbStringProperty(
        m_xcbConn, activeWin, static_cast<xcb_atom_t>(m_atomNetWmName), static_cast<xcb_atom_t>(m_atomUtf8String));
    if (title.empty()) {
        title = readXcbStringProperty(m_xcbConn, activeWin, XCB_ATOM_WM_NAME, XCB_ATOM_STRING);
    }

    std::string wmClassRaw = readXcbStringProperty(
        m_xcbConn, activeWin, static_cast<xcb_atom_t>(m_atomWmClass), XCB_ATOM_STRING);
    std::string resClass;
    if (!wmClassRaw.empty()) {
        const std::size_t nulPos = wmClassRaw.find('\0');
        if (nulPos != std::string::npos && nulPos + 1 < wmClassRaw.size()) {
            const std::size_t endPos = wmClassRaw.find('\0', nulPos + 1);
            resClass = wmClassRaw.substr(nulPos + 1, endPos == std::string::npos ? std::string::npos : endPos - (nulPos + 1));
        } else {
            resClass = wmClassRaw.substr(0, nulPos);
        }
    }

    std::uint32_t pid = 0;
    if (m_atomNetWmPid != XCB_ATOM_NONE) {
        const xcb_get_property_cookie_t pidCookie = xcb_get_property(
            m_xcbConn, 0, activeWin, static_cast<xcb_atom_t>(m_atomNetWmPid), XCB_ATOM_CARDINAL, 0, 1);
        xcb_get_property_reply_t* pidReply = xcb_get_property_reply(m_xcbConn, pidCookie, nullptr);
        if (pidReply) {
            if (xcb_get_property_value_length(pidReply) >= static_cast<int>(sizeof(std::uint32_t))) {
                std::memcpy(&pid, xcb_get_property_value(pidReply), sizeof(std::uint32_t));
            }
            std::free(pidReply);
        }
    }

    bool fullScreen = false;
    if (m_atomNetWmState != XCB_ATOM_NONE && m_atomNetWmStateFullscreen != XCB_ATOM_NONE) {
        const xcb_get_property_cookie_t stateCookie = xcb_get_property(
            m_xcbConn, 0, activeWin, static_cast<xcb_atom_t>(m_atomNetWmState), XCB_ATOM_ATOM, 0, 32);
        xcb_get_property_reply_t* stateReply = xcb_get_property_reply(m_xcbConn, stateCookie, nullptr);
        if (stateReply) {
            const int count = xcb_get_property_value_length(stateReply) / static_cast<int>(sizeof(xcb_atom_t));
            const auto* atoms = static_cast<const xcb_atom_t*>(xcb_get_property_value(stateReply));
            for (int i = 0; i < count; ++i) {
                if (atoms[i] == static_cast<xcb_atom_t>(m_atomNetWmStateFullscreen)) {
                    fullScreen = true;
                    break;
                }
            }
            std::free(stateReply);
        }
    }

    int width = 0;
    int height = 0;
    const xcb_get_geometry_cookie_t geomCookie = xcb_get_geometry(m_xcbConn, activeWin);
    xcb_get_geometry_reply_t* geomReply = xcb_get_geometry_reply(m_xcbConn, geomCookie, nullptr);
    if (geomReply) {
        width = static_cast<int>(geomReply->width);
        height = static_cast<int>(geomReply->height);
        // XWayland sizes are not always in the units of the screen.
        if (!fullScreen && QGuiApplication::platformName() == QStringLiteral("xcb")) {
            const xcb_translate_coordinates_cookie_t transCookie =
                xcb_translate_coordinates(m_xcbConn, activeWin, root, 0, 0);
            xcb_translate_coordinates_reply_t* transReply =
                xcb_translate_coordinates_reply(m_xcbConn, transCookie, nullptr);
            if (transReply) {
                const QPoint winCenter(transReply->dst_x + width / 2, transReply->dst_y + height / 2);
                std::free(transReply);
                if (QScreen* scr = QGuiApplication::screenAt(winCenter)) {
                    const QRect g = scr->geometry();
                    if (width >= g.width() && height >= g.height()) {
                        fullScreen = true;
                    }
                }
            }
        }
        std::free(geomReply);
    }

    return buildActiveWindowInfo(
        QString::fromStdString(title),
        QString::fromStdString(resClass),
        pid,
        width,
        height,
        fullScreen);
#else
    return {};
#endif
}

}
