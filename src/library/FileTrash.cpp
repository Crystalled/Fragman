#include "library/FileTrash.h"

#include <QDir>
#include <QFile>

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

}

void setPermanent(bool permanent) { g_permanent = permanent; }

bool discard(const QString& path)
{
    if (isHeldElsewhere(path)) {
        return false;
    }
    return (!g_permanent && QFile::moveToTrash(path)) || QFile::remove(path);
}

}
