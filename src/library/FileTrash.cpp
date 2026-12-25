#include "library/FileTrash.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fragman::file_trash {

namespace {

bool g_permanent = false;

bool isHeldElsewhere(const QString& path)
{
#ifdef _WIN32
    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    const HANDLE file = CreateFileW(native.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_SHARING_VIOLATION;
    }
    CloseHandle(file);
#else
    Q_UNUSED(path);
#endif
    return false;
}

QString moveTo(const QString& path, const QString& folder)
{
    if (isHeldElsewhere(path)) {
        return {};
    }
    const QFileInfo info(path);
    QString target = folder + QLatin1Char('/') + info.fileName();
    for (int copy = 2; QFileInfo::exists(target); ++copy) {
        target = folder + QLatin1Char('/') + info.completeBaseName() + QStringLiteral(" (%1).").arg(copy) + info.suffix();
    }
    return QFile::rename(path, target) ? target : QString();
}

}

void setPermanent(bool permanent) { g_permanent = permanent; }

bool discard(const QString& path)
{
    if (isHeldElsewhere(path)) {
        return false;
    }
    return (!g_permanent && QFile::moveToTrash(path)) || QFile::remove(path);
}

QString moveIn(const QString& path)
{
    const QString folder = QFileInfo(path).absolutePath() + QLatin1Char('/') + QLatin1String(kFolder);
    [[maybe_unused]] const bool existed = QFileInfo::exists(folder);
    if (!QDir().mkpath(folder)) {
        return {};
    }
#ifdef _WIN32
    if (!existed) {
        SetFileAttributesW(QDir::toNativeSeparators(folder).toStdWString().c_str(), FILE_ATTRIBUTE_HIDDEN);
    }
#endif
    return moveTo(path, folder);
}

QString moveOut(const QString& path)
{
    return moveTo(path, QFileInfo(originalPath(path)).absolutePath());
}

QString originalPath(const QString& path)
{
    const QFileInfo info(path);
    return QFileInfo(info.absolutePath()).absolutePath() + QLatin1Char('/') + info.fileName();
}

bool erase(const QString& path)
{
    return !QFileInfo::exists(path) || (!isHeldElsewhere(path) && QFile::remove(path));
}

}
