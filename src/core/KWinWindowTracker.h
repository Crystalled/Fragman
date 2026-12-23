#pragma once

#include "capture/ICaptureBackend.h"

#include <QObject>
#include <QString>

#include <mutex>

struct xcb_connection_t;

namespace clipstudio {

class KWinWindowTracker : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.clipstudio.WindowTracker")

public:
    explicit KWinWindowTracker(QObject* parent = nullptr);
    ~KWinWindowTracker() override;

    bool initialize();
    void shutdown();

    bool isAvailable() const;
    ActiveWindowInfo activeWindow() const;

public slots:
    Q_SCRIPTABLE void onActiveWindowChanged(
        const QString& caption,
        const QString& resourceClass,
        const QString& pidStr,
        const QString& widthStr,
        const QString& heightStr,
        bool fullScreen);

signals:
    void activeWindowChanged(const clipstudio::ActiveWindowInfo& info);

private:
    bool initWaylandKWin();
    void shutdownWaylandKWin();
    bool initX11Fallback();
    void shutdownX11Fallback();
    ActiveWindowInfo queryX11ActiveWindow() const;

    mutable std::mutex m_mutex;
    bool m_available = false;
    bool m_waylandMode = false;
    bool m_x11Mode = false;
    ActiveWindowInfo m_activeWindow;

    QString m_dbusServiceName;
    QString m_scriptName;
    QString m_scriptPath;
    bool m_objectRegistered = false;
    bool m_serviceRegistered = false;
    bool m_scriptLoaded = false;

    xcb_connection_t* m_xcbConn = nullptr;
    unsigned int m_xcbRootWindow = 0;
    unsigned int m_atomNetActiveWindow = 0;
    unsigned int m_atomNetWmPid = 0;
    unsigned int m_atomNetWmName = 0;
    unsigned int m_atomUtf8String = 0;
    unsigned int m_atomWmClass = 0;
    unsigned int m_atomNetWmState = 0;
    unsigned int m_atomNetWmStateFullscreen = 0;
};

}
