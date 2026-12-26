#include "core/FilePicker.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>
#include <QWindow>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>

#include <atomic>
#include <thread>
#else
#include <QFileDialog>
#endif

namespace fragman::file_picker {

#ifdef _WIN32

namespace {

std::atomic<bool> g_open{false};

QString show(const Request& request, HWND owner, const QString& fallbackDir)
{
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return {};
    }
    const bool folder = request.filterPattern.isEmpty();
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    const std::wstring title = request.title.toStdWString();
    dialog->SetTitle(title.c_str());
    const std::wstring filterName = request.filterName.toStdWString();
    const std::wstring filterPattern = request.filterPattern.toStdWString();
    if (!folder) {
        const COMDLG_FILTERSPEC filter{filterName.c_str(), filterPattern.c_str()};
        dialog->SetFileTypes(1, &filter);
    }

    QString start;
    if (!request.currentPath.isEmpty()) {
        start = folder ? request.currentPath : QFileInfo(request.currentPath).absolutePath();
    }
    const bool known = !start.isEmpty() && QDir(start).exists();
    const std::wstring startPath = QDir::toNativeSeparators(known ? start : fallbackDir).toStdWString();
    IShellItem* startItem = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(startPath.c_str(), nullptr, IID_PPV_ARGS(&startItem)))) {
        known ? dialog->SetFolder(startItem) : dialog->SetDefaultFolder(startItem);
        startItem->Release();
    }

    QString result;
    IShellItem* item = nullptr;
    if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            result = QDir::fromNativeSeparators(QString::fromWCharArray(path));
            CoTaskMemFree(path);
        }
        item->Release();
    }
    dialog->Release();
    return result;
}

}

void open(QObject* context, QWindow* owner, const Request& request, std::function<void(const QString&)> chosen)
{
    if (g_open.exchange(true)) {
        return;
    }
    const HWND ownerHandle = owner ? reinterpret_cast<HWND>(owner->winId()) : nullptr;
    const QString fallbackDir = QStandardPaths::writableLocation(
        request.filterPattern.isEmpty() ? QStandardPaths::MoviesLocation : QStandardPaths::MusicLocation);
    std::thread([context = QPointer<QObject>(context), request, ownerHandle, fallbackDir, chosen = std::move(chosen)]() {
        QString path;
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
            path = show(request, ownerHandle, fallbackDir);
            CoUninitialize();
        }
        g_open = false;
        if (QCoreApplication* app = QCoreApplication::instance(); app && !path.isEmpty()) {
            QMetaObject::invokeMethod(app, [context, chosen, path]() {
                if (context) {
                    chosen(path);
                }
            }, Qt::QueuedConnection);
        }
    }).detach();
}

#else

void open(QObject* context, QWindow* owner, const Request& request, std::function<void(const QString&)> chosen)
{
    static QPointer<QFileDialog> current;
    if (current) {
        current->raise();
        current->activateWindow();
        return;
    }
    const bool folder = request.filterPattern.isEmpty();
    QString start;
    if (!request.currentPath.isEmpty()) {
        start = folder ? request.currentPath : QFileInfo(request.currentPath).absolutePath();
    }
    if (start.isEmpty() || !QDir(start).exists()) {
        start = QStandardPaths::writableLocation(
            folder ? QStandardPaths::MoviesLocation : QStandardPaths::MusicLocation);
    }

    current = new QFileDialog(nullptr, request.title, start);
    current->setAttribute(Qt::WA_DeleteOnClose);
    current->setFileMode(folder ? QFileDialog::Directory : QFileDialog::ExistingFile);
    if (folder) {
        current->setOption(QFileDialog::ShowDirsOnly);
    } else {
        current->setNameFilter(QStringLiteral("%1 (%2)").arg(request.filterName, request.filterPattern));
    }
    if (owner) {
        current->winId();
        current->windowHandle()->setTransientParent(owner);
    }
    QObject::connect(current, &QFileDialog::fileSelected, context, [chosen = std::move(chosen)](const QString& path) {
        if (!path.isEmpty()) {
            chosen(path);
        }
    });
    current->open();
}

#endif

}
