#include "core/FormerName.h"

#include "core/ConfigManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#endif

namespace fragman::former_name {

namespace {

void setNames(const QString& name)
{
    QCoreApplication::setOrganizationName(name);
    QCoreApplication::setApplicationName(name);
}

}

void applyApplicationName()
{
    setNames(QStringLiteral("Fragman"));
    if (QFile::exists(ConfigManager::resolveDefaultConfigPath())) {
        return;
    }
    setNames(QStringLiteral("ClipStudio"));
    if (!QFile::exists(ConfigManager::resolveDefaultConfigPath())) {
        setNames(QStringLiteral("Fragman"));
    }
}

#ifdef _WIN32

namespace {

// Writes a copy of the shortcut "from" that starts "executable". Fails if "from" starts something else than "former".
bool copyShortcut(const QString& from, const QString& to, const QString& former, const QString& executable)
{
    IShellLinkW* link = nullptr;
    IPersistFile* file = nullptr;
    const auto native = [](const QString& path) { return QDir::toNativeSeparators(path).toStdWString(); };
    bool copied = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) &&
        SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) &&
        SUCCEEDED(file->Load(native(from).c_str(), STGM_READ))) {
        wchar_t target[MAX_PATH]{};
        copied = link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH) == S_OK &&
            QFileInfo(QString::fromWCharArray(target)) == QFileInfo(former) &&
            SUCCEEDED(link->SetPath(native(executable).c_str())) &&
            SUCCEEDED(link->SetIconLocation(native(executable).c_str(), 0)) &&
            SUCCEEDED(file->Save(native(to).c_str(), TRUE));
    }
    if (file) {
        file->Release();
    }
    if (link) {
        link->Release();
    }
    return copied;
}

}

void renameShortcuts(const QStringList& folders, const QString& appDir)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const QString former = QDir(appDir).filePath(QStringLiteral("ClipStudio.exe"));
    const QString executable = QDir(appDir).filePath(QStringLiteral("Fragman.exe"));
    for (const QString& folder : folders) {
        const QString from = QDir(folder).filePath(QStringLiteral("ClipStudio.lnk"));
        const QString to = QDir(folder).filePath(QStringLiteral("Fragman.lnk"));
        if (QFile::exists(from) && copyShortcut(from, to, former, executable)) {
            QFile::remove(from);
        }
    }
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
}

void updateInstallation(const QString& appDir)
{
    const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    const QString menu = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    renameShortcuts({desktop, menu, menu + QStringLiteral("/ClipStudio")}, appDir);

    QSettings key(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
                                 "{6F1C2B8E-4E7A-4C55-9D1E-3A2B7C9E5F41}_is1"), QSettings::Registry64Format);
    const QString location = key.value(QStringLiteral("InstallLocation")).toString();
    if (!location.isEmpty() && QDir(location) == QDir(appDir) &&
        key.value(QStringLiteral("DisplayName")).toString() == QStringLiteral("ClipStudio")) {
        key.setValue(QStringLiteral("DisplayName"), QStringLiteral("Fragman"));
        key.setValue(QStringLiteral("DisplayIcon"),
                     QDir::toNativeSeparators(QDir(appDir).filePath(QStringLiteral("Fragman.exe"))));
    }
}

#else

void removeDesktopEntry()
{
    const QDir data(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
    QFile entry(data.filePath(QStringLiteral("applications/clipstudio.desktop")));
    if (entry.open(QIODevice::ReadOnly) && entry.readAll().contains("\nX-ClipStudio-Managed=true")) {
        entry.close();
        entry.remove();
        QFile::remove(data.filePath(QStringLiteral("icons/hicolor/256x256/apps/clipstudio.png")));
    }
}

#endif

}
