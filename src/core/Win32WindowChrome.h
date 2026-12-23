#pragma once

#include <QPointer>

#ifdef _WIN32
#include <QAbstractNativeEventFilter>
#include <QByteArray>
#include <QtTypes>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

class QQuickItem;
class QQuickWindow;

namespace clipstudio {

class Win32WindowChrome
#ifdef _WIN32
    : public QAbstractNativeEventFilter
#endif
{
public:
    Win32WindowChrome();
    ~Win32WindowChrome()
#ifdef _WIN32
        override
#endif
        ;

    Win32WindowChrome(const Win32WindowChrome&) = delete;
    Win32WindowChrome& operator=(const Win32WindowChrome&) = delete;

    bool attach(QQuickWindow* window);
    void syncWindowState(bool fullscreen);
    void detach();

#ifdef _WIN32
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    bool isPointInDraggableTitleBar(int screenX, int screenY);

    QPointer<QQuickWindow> m_window;
    QPointer<QQuickItem> m_titleBarItem;
    QPointer<QQuickItem> m_commandPaletteItem;
    HWND m_hwnd = nullptr;
    HICON m_smallIcon = nullptr;
    HICON m_bigIcon = nullptr;
    bool m_filterInstalled = false;
#endif
};

}
