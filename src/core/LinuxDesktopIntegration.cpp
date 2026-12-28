#include "core/LinuxDesktopIntegration.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSaveFile>
#include <QStandardPaths>

#if defined(FRAGMAN_HAS_QT_DBUS)
#include <QDBusConnection>
#include <QDBusArgument>
#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusReply>
#endif

#include <spdlog/spdlog.h>

#include <algorithm>

static void initIconResource()
{
#ifdef FRAGMAN_HAS_ICON_RESOURCES
    Q_INIT_RESOURCE(fragman_icons);
#endif
}

#if defined(FRAGMAN_HAS_QT_DBUS)
struct UnitProperty {
    QString name;
    QDBusVariant value;
};

struct AuxiliaryUnit {
    QString name;
    QList<UnitProperty> properties;
};

Q_DECLARE_METATYPE(UnitProperty)
Q_DECLARE_METATYPE(AuxiliaryUnit)

static QDBusArgument& operator<<(QDBusArgument& argument, const UnitProperty& property)
{
    argument.beginStructure();
    argument << property.name << property.value;
    argument.endStructure();
    return argument;
}

static const QDBusArgument& operator>>(const QDBusArgument& argument, UnitProperty& property)
{
    argument.beginStructure();
    argument >> property.name >> property.value;
    argument.endStructure();
    return argument;
}

static QDBusArgument& operator<<(QDBusArgument& argument, const AuxiliaryUnit& unit)
{
    argument.beginStructure();
    argument << unit.name << unit.properties;
    argument.endStructure();
    return argument;
}

static const QDBusArgument& operator>>(const QDBusArgument& argument, AuxiliaryUnit& unit)
{
    argument.beginStructure();
    argument >> unit.name >> unit.properties;
    argument.endStructure();
    return argument;
}
#endif

namespace fragman {

namespace {

constexpr const char* kManagedKey = "X-Fragman-Managed";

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

bool hasControlCharacter(const QString& text)
{
    return std::any_of(text.begin(), text.end(), [](QChar c) { return c.unicode() < 0x20; });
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
               "Name=Fragman\n"
               "GenericName=Game Clip Recorder\n"
               "Comment=Low-overhead game clipping, instant replay, screenshot, and editing studio\n"
               "Exec=%1\n"
               "TryExec=%2\n"
               "Icon=%3\n"
               "Terminal=false\n"
               "Categories=AudioVideo;Video;Recorder;\n"
               "Keywords=clip;replay;record;screenshot;gaming;vaapi;\n"
               "StartupWMClass=%3\n"
               "# Rewritten by Fragman at startup; remove the next line to keep manual edits.\n"
               "%4=true\n")
        .arg(quoteExecArgument(command), escapeStringValue(command), desktopAppId(), QLatin1String(kManagedKey))
        .toUtf8();
}

}

QString desktopAppId()
{
    return QStringLiteral("fragman");
}

QString desktopExecArgument(const QString& argument)
{
    return hasControlCharacter(argument) ? QString() : quoteExecArgument(argument);
}

// Whatever another AppImage starts inherits its variables, so they only count
// when this program runs from inside the mounted image.
QString ownAppImage()
{
    const QString mount = QFileInfo(qEnvironmentVariable("APPDIR")).canonicalFilePath();
    const QString program = QFileInfo(QStringLiteral("/proc/self/exe")).canonicalFilePath();
    const QFileInfo image(qEnvironmentVariable("APPIMAGE"));
    if (mount.isEmpty() || !program.startsWith(mount + QLatin1Char('/')) || !image.isFile()) {
        return {};
    }
    return image.absoluteFilePath();
}

QString launchCommandPath()
{
    if (const QString image = ownAppImage(); !image.isEmpty()) {
        return image;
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
    if (dataDir.isEmpty() || command.isEmpty() || hasControlCharacter(command)) {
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
    const QByteArray icon = readFile(QStringLiteral(":/icons/fragman_256.png"));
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
#if defined(FRAGMAN_HAS_QT_DBUS)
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

// systemd stops every process of the app at once. The one that serves the AppImage's files gets a
// unit of its own that stops after the app, which otherwise crashes while it closes.
void keepAppImageMounted()
{
#if defined(FRAGMAN_HAS_QT_DBUS)
    const QString appImage = QFileInfo(qEnvironmentVariable("APPIMAGE")).canonicalFilePath();
    const QByteArray ownGroup = readFile(QStringLiteral("/proc/self/cgroup")).trimmed();
    const QString ownUnit = QString::fromUtf8(ownGroup.mid(ownGroup.lastIndexOf('/') + 1));
    if (appImage.isEmpty() || !(ownUnit.endsWith(QLatin1String(".service")) || ownUnit.endsWith(QLatin1String(".scope")))) {
        return;
    }

    QList<uint> servers;
    const QStringList processes = QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& entry : processes) {
        bool number = false;
        const uint pid = entry.toUInt(&number);
        const QString process = QStringLiteral("/proc/") + entry;
        if (number && QFile::symLinkTarget(process + QStringLiteral("/exe")) == appImage &&
            readFile(process + QStringLiteral("/cgroup")).trimmed() == ownGroup) {
            servers += pid;
        }
    }
    if (servers.isEmpty()) {
        return;
    }

    qDBusRegisterMetaType<UnitProperty>();
    qDBusRegisterMetaType<QList<UnitProperty>>();
    qDBusRegisterMetaType<AuxiliaryUnit>();
    qDBusRegisterMetaType<QList<AuxiliaryUnit>>();
    qDBusRegisterMetaType<QList<uint>>();
    const auto property = [](const char* name, const QVariant& value) {
        return UnitProperty{QString::fromLatin1(name), QDBusVariant(value)};
    };
    const QList<UnitProperty> properties{
        property("Description", QStringLiteral("Fragman AppImage files")),
        property("PIDs", QVariant::fromValue(servers)),
        property("Before", QStringList{ownUnit}),
        property("CollectMode", QStringLiteral("inactive-or-failed")),
    };
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.systemd1"), QStringLiteral("/org/freedesktop/systemd1"),
        QStringLiteral("org.freedesktop.systemd1.Manager"), QStringLiteral("StartTransientUnit"));
    call << QStringLiteral("fragman-files-%1.scope").arg(QCoreApplication::applicationPid())
         << QStringLiteral("fail") << QVariant::fromValue(properties)
         << QVariant::fromValue(QList<AuxiliaryUnit>{});
    const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 2000);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        spdlog::info("The AppImage's files have no unit of their own: {}", reply.errorMessage().toStdString());
    }
#endif
}

}
