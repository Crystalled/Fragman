#include "library/FileTrash.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QStringList>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fragman::file_trash {

namespace {

QMutex g_holdMutex;
QHash<QString, int> g_holds;

bool isHeldElsewhere(const QString& path)
{
    {
        QMutexLocker locker(&g_holdMutex);
        if (g_holds.contains(QFileInfo(path).absoluteFilePath())) {
            return true;
        }
    }
#ifdef _WIN32
    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    const HANDLE file = CreateFileW(native.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_SHARING_VIOLATION;
    }
    CloseHandle(file);
#endif
    return false;
}

// Also true for a link that leads nowhere.
bool present(const QString& path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

QString moveTo(const QString& path, const QString& folder)
{
    if (isHeldElsewhere(path)) {
        return {};
    }
    const QFileInfo info(path);
    QString target = folder + QLatin1Char('/') + info.fileName();
    for (int copy = 2; present(target); ++copy) {
        target = folder + QLatin1Char('/') + info.completeBaseName() + QStringLiteral(" (%1).").arg(copy) + info.suffix();
    }
    return QFile::rename(path, target) ? target : QString();
}

}

void hold(const QString& path)
{
    QMutexLocker locker(&g_holdMutex);
    ++g_holds[QFileInfo(path).absoluteFilePath()];
}

void release(const QString& path)
{
    QMutexLocker locker(&g_holdMutex);
    const auto it = g_holds.find(QFileInfo(path).absoluteFilePath());
    if (it != g_holds.end() && --it.value() <= 0) {
        g_holds.erase(it);
    }
}

bool isMediaFile(const QString& path)
{
    static const QStringList kSuffixes{
        QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("png"), QStringLiteral("webp"),
        QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("gif")};
    return kSuffixes.contains(QFileInfo(path).suffix().toLower());
}

bool hasOwnName(const QString& path)
{
    static const QRegularExpression stamp(QStringLiteral("(^|_)\\d{4}-\\d{2}-\\d{2}_\\d{2}-\\d{2}-\\d{2}"));
    return stamp.match(QFileInfo(path).completeBaseName()).hasMatch();
}

bool isInTrash(const QString& path)
{
    const QString folder = QFileInfo(QFileInfo(path).absolutePath()).fileName();
    return folder == QLatin1String(kFolder) || folder == QLatin1String(kOldFolder);
}

bool mayExpire(const QString& path)
{
    const QString folder = QFileInfo(QFileInfo(path).absolutePath()).fileName();
    return isMediaFile(path) &&
        (folder == QLatin1String(kFolder) || (folder == QLatin1String(kOldFolder) && hasOwnName(path)));
}

QString moveIn(const QString& path)
{
    const QString folder = QFileInfo(path).absolutePath() + QLatin1Char('/') + QLatin1String(kFolder);
    [[maybe_unused]] const bool existed = QFileInfo::exists(folder);
    if (QFileInfo(folder).isSymLink() || !QDir().mkpath(folder)) {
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
    const QString original = originalPath(path);
    return original.isEmpty() ? QString() : moveTo(path, QFileInfo(original).absolutePath());
}

QString originalPath(const QString& path)
{
    if (!isInTrash(path)) {
        return {};
    }
    const QFileInfo info(path);
    return QFileInfo(info.absolutePath()).absolutePath() + QLatin1Char('/') + info.fileName();
}

bool erase(const QString& path)
{
    return !present(path) || (!isHeldElsewhere(path) && QFile::remove(path));
}

}
