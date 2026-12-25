#pragma once

#include <QString>

#include <functional>

class QObject;
class QWindow;

namespace fragman::file_picker {

struct Request {
    QString title;
    QString currentPath;  // opened at this file's or folder's place when set
    QString filterName;
    QString filterPattern;  // empty picks a folder
};

// Calls back on the caller's thread with the chosen path, or not at all when cancelled.
// On Windows the dialog runs on its own thread: a slow drive or Explorer extension must not freeze the app.
void open(QObject* context, QWindow* owner, const Request& request, std::function<void(const QString&)> chosen);

}
