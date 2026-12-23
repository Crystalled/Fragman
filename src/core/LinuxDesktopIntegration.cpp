#include "core/LinuxDesktopIntegration.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSaveFile>
#include <QStandardPaths>

#if defined(CLIPSTUDIO_HAS_QT_DBUS)
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusReply>
#endif

#include <spdlog/spdlog.h>

static void initIconResource()
{
#ifdef CLIPSTUDIO_HAS_ICON_RESOURCES
    Q_INIT_RESOURCE(clipstudio_icons);
#endif
}

namespace clipstudio {

namespace {

constexpr const char* kManagedKey = "X-ClipStudio-Managed";

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool pathExists(const QString& path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

bool isManagedEntry(const QByteArray& content)
{
    const QByteArray marker = QByteArray(kManagedKey) + "=true";
    for (const QByteArray& line : content.split('\n')) {
        if (line.trimmed() == marker) {
            return true;
        }
    }
    return false;
}

bool writeAtomically(const QString& path, const QByteArray& content)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        return false;
    }
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.commit();
}

bool systemEntryExists(const QString& userDataDir, const QString& relativePath)
{
    const QString appDir = QDir::cleanPath(qEnvironmentVariable("APPDIR"));
    for (const QString& dir : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation)) {
        const QString clean = QDir::cleanPath(dir);
        if (clean == QDir::cleanPath(userDataDir) ||
            (qEnvironmentVariableIsSet("APPDIR") && !appDir.isEmpty() &&
             (clean == appDir || clean.startsWith(appDir + QLatin1Char('/'))))) {
            continue;
        }
        if (QFileInfo::exists(clean + QLatin1Char('/') + relativePath)) {
            return true;
        }
    }
    return false;
}

QString escapeStringValue(QString value)
{
    return value.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
}

QString quoteExecArgument(const QString& path)
{
    QString quoted;
    for (const QChar c : path) {
        if (c == QLatin1Char('"') || c == QLatin1Char('`') || c == QLatin1Char('$') || c == QLatin1Char('\\')) {
            quoted += QLatin1Char('\\');
        } else if (c == QLatin1Char('%')) {
            quoted += QLatin1Char('%');
        }
        quoted += c;
    }
    return QLatin1Char('"') + escapeStringValue(quoted) + QLatin1Char('"');
}

QByteArray buildDesktopEntry(const QString& command)
{
    return QStringLiteral(
               "[Desktop Entry]\n"
               "Type=Application\n"
               "Version=1.0\n"
               "Name=ClipStudio\n"
               "GenericName=Game Clip Recorder\n"
               "Comment=Low-overhead game clipping, instant replay, screenshot, and editing studio\n"
               "Exec=%1\n"
               "TryExec=%2\n"
               "Icon=%3\n"
               "Terminal=false\n"
               "Categories=AudioVideo;Video;Recorder;\n"
               "Keywords=clip;replay;record;screenshot;gaming;vaapi;\n"
               "StartupWMClass=%3\n"
               "# Rewritten by ClipStudio at startup; remove the next line to keep manual edits.\n"
               "%4=true\n")
        .arg(quoteExecArgument(command), escapeStringValue(command), desktopAppId(), QLatin1String(kManagedKey))
        .toUtf8();
}

}

QString desktopAppId()
{
    return QStringLiteral("clipstudio");
}

QString desktopExecArgument(const QString& argument)
{
    return quoteExecArgument(argument);
}

QString launchCommandPath()
{
    const QString appImage = qEnvironmentVariable("APPIMAGE");
    if (!appImage.isEmpty() && QFileInfo(appImage).isFile()) {
        return QFileInfo(appImage).absoluteFilePath();
    }
    if (QCoreApplication::instance()) {
        return QCoreApplication::applicationFilePath();
    }
    return QFileInfo(QStringLiteral("/proc/self/exe")).symLinkTarget();
}

bool ensureDesktopEntry()
{
    initIconResource();
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString command = launchCommandPath();
    if (dataDir.isEmpty() || command.isEmpty() || command.contains(QLatin1Char('\n'))) {
        return false;
    }

    const QString relativeEntry = QStringLiteral("applications/%1.desktop").arg(desktopAppId());
    const QString entryPath = dataDir + QLatin1Char('/') + relativeEntry;
    const QByteArray current = readFile(entryPath);
    const bool present = pathExists(entryPath);
    const bool ours = present && isManagedEntry(current);

    if (present && !ours) {
        return QFileInfo::exists(entryPath);
    }
    if (systemEntryExists(dataDir, relativeEntry)) {
        if (ours) {
            QFile::remove(entryPath);
        }
        return true;
    }

    const QString iconPath =
        dataDir + QStringLiteral("/icons/hicolor/256x256/apps/%1.png").arg(desktopAppId());
    const QByteArray icon = readFile(QStringLiteral(":/icons/clipstudio_256.png"));
    if (!icon.isEmpty() && (ours || !pathExists(iconPath)) && readFile(iconPath) != icon &&
        !writeAtomically(iconPath, icon)) {
        spdlog::warn("Desktop integration: failed to write icon '{}'", iconPath.toStdString());
    }

    const QByteArray wanted = buildDesktopEntry(command);
    if (current == wanted) {
        return true;
    }
    if (!writeAtomically(entryPath, wanted)) {
        spdlog::warn("Desktop integration: failed to write '{}'", entryPath.toStdString());
        return ours;
    }
    spdlog::info("Desktop integration: wrote '{}'", entryPath.toStdString());
    return true;
}

bool registerPortalAppId()
{
#if defined(CLIPSTUDIO_HAS_QT_DBUS)
    constexpr int kTimeoutMs = 3000;
    const QString service = QStringLiteral("org.freedesktop.portal.Desktop");
    static QString registeredOwner;

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return false;
    }
    if (!registeredOwner.isEmpty() && bus.interface()->serviceOwner(service).value() == registeredOwner) {
        return true;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        service,
        QStringLiteral("/org/freedesktop/portal/desktop"),
        QStringLiteral("org.freedesktop.host.portal.Registry"),
        QStringLiteral("Register"));
    msg << desktopAppId() << QVariantMap{};
    const QDBusMessage reply = bus.call(msg, QDBus::Block, kTimeoutMs);

    if (reply.type() == QDBusMessage::ErrorMessage) {
        const QDBusError::ErrorType error = QDBusError(reply).type();
        const bool noRegistry = error == QDBusError::UnknownMethod || error == QDBusError::UnknownInterface ||
                                error == QDBusError::UnknownObject;
        const bool registeredByQt = QGuiApplication::desktopFileName() == desktopAppId() &&
                                    reply.errorMessage().contains(QLatin1String("already associated"));
        if (!noRegistry && !registeredByQt) {
            spdlog::warn("Portal app id registration failed: {}", reply.errorMessage().toStdString());
            return false;
        }
    }
    registeredOwner = reply.service();
    if (registeredOwner.isEmpty()) {
        registeredOwner = bus.interface()->serviceOwner(service).value();
    }
    return true;
#else
    return false;
#endif
}

}
