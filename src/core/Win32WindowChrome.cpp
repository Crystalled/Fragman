#include "core/Win32WindowChrome.h"

#include <QQuickItem>
#include <QQuickWindow>

#ifdef _WIN32
#include <QCoreApplication>
#include <QGuiApplication>
#include <QList>
#include <QPointF>

#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>
#endif

namespace clipstudio {

Win32WindowChrome::Win32WindowChrome() = default;

Win32WindowChrome::~Win32WindowChrome()
{
    detach();
}

#ifdef _WIN32

bool Win32WindowChrome::attach(QQuickWindow* window)
{
    detach();

    if (!window) {
        return false;
    }

    if (QGuiApplication::platformName().compare(QStringLiteral("windows"), Qt::CaseInsensitive) != 0) {
        return false;
    }

    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd) {
        return false;
    }

    m_window = window;
    m_hwnd = hwnd;
    m_titleBarItem = window->findChild<QQuickItem*>(QStringLiteral("customTitleBar"));
    m_commandPaletteItem = window->findChild<QQuickItem*>(QStringLiteral("commandPaletteOverlay"));

    if (QCoreApplication* app = QCoreApplication::instance()) {
        app->installNativeEventFilter(this);
        m_filterInstalled = true;
    }

    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    style &= ~static_cast<LONG_PTR>(WS_POPUP);
    style |= static_cast<LONG_PTR>(
        WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
    SetWindowLongPtrW(hwnd, GWL_STYLE, style);

    constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
    constexpr DWORD kDwmwaUseImmersiveDarkModeFallback = 19;
    constexpr DWORD kDwmwaWindowCornerPreference = 33;
    constexpr DWORD kDwmwcpRound = 2;
    constexpr DWORD kDwmwaBorderColor = 34;
    constexpr DWORD kDwmwaCaptionColor = 35;

    const BOOL darkMode = TRUE;
    if (FAILED(DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &darkMode, sizeof(darkMode)))) {
        DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkModeFallback, &darkMode, sizeof(darkMode));
    }

    const DWORD cornerPref = kDwmwcpRound;
    DwmSetWindowAttribute(hwnd, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));

    const COLORREF borderColor = RGB(0x28, 0x28, 0x28);
    DwmSetWindowAttribute(hwnd, kDwmwaBorderColor, &borderColor, sizeof(borderColor));

    const COLORREF captionColor = RGB(0x07, 0x07, 0x08);
    DwmSetWindowAttribute(hwnd, kDwmwaCaptionColor, &captionColor, sizeof(captionColor));

    const MARGINS shadowMargins{0, 0, 0, 1};
    DwmExtendFrameIntoClientArea(hwnd, &shadowMargins);

    SetWindowPos(
        hwnd,
        nullptr,
        0,
        0,
        0,
        0,
        SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);

    const UINT rawDpi = GetDpiForWindow(hwnd);
    const UINT dpi = (rawDpi > 0u) ? rawDpi : 96u;
    int smallW = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
    int smallH = GetSystemMetricsForDpi(SM_CYSMICON, dpi);
    int bigW = GetSystemMetricsForDpi(SM_CXICON, dpi);
    int bigH = GetSystemMetricsForDpi(SM_CYICON, dpi);
    if (smallW <= 0) {
        smallW = GetSystemMetrics(SM_CXSMICON);
    }
    if (smallH <= 0) {
        smallH = GetSystemMetrics(SM_CYSMICON);
    }
    if (bigW <= 0) {
        bigW = GetSystemMetrics(SM_CXICON);
    }
    if (bigH <= 0) {
        bigH = GetSystemMetrics(SM_CYICON);
    }

    if (HMODULE module = GetModuleHandleW(nullptr)) {
        m_smallIcon = static_cast<HICON>(
            LoadImageW(module, MAKEINTRESOURCEW(101), IMAGE_ICON, smallW, smallH, LR_DEFAULTCOLOR));
        if (m_smallIcon) {
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(m_smallIcon));
        }

        m_bigIcon = static_cast<HICON>(
            LoadImageW(module, MAKEINTRESOURCEW(101), IMAGE_ICON, bigW, bigH, LR_DEFAULTCOLOR));
        if (m_bigIcon) {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(m_bigIcon));
        }
    }

    return true;
}

void Win32WindowChrome::syncWindowState(bool fullscreen)
{
    if (!m_hwnd || !IsWindow(m_hwnd)) {
        return;
    }

    constexpr DWORD kDwmwaWindowCornerPreference = 33;
    constexpr DWORD kDwmwcpDoNotRound = 1;
    constexpr DWORD kDwmwcpRound = 2;

    if (fullscreen) {
        const DWORD cornerPref = kDwmwcpDoNotRound;
        DwmSetWindowAttribute(m_hwnd, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));
        return;
    }

    LONG_PTR style = GetWindowLongPtrW(m_hwnd, GWL_STYLE);
    style &= ~static_cast<LONG_PTR>(WS_POPUP);
    style |= static_cast<LONG_PTR>(
        WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
    SetWindowLongPtrW(m_hwnd, GWL_STYLE, style);

    const DWORD cornerPref = kDwmwcpRound;
    DwmSetWindowAttribute(m_hwnd, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));

    const MARGINS shadowMargins{0, 0, 0, 1};
    DwmExtendFrameIntoClientArea(m_hwnd, &shadowMargins);

    SetWindowPos(
        m_hwnd,
        nullptr,
        0,
        0,
        0,
        0,
        SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
}

void Win32WindowChrome::detach()
{
    if (m_filterInstalled) {
        if (QCoreApplication* app = QCoreApplication::instance()) {
            app->removeNativeEventFilter(this);
        }
        m_filterInstalled = false;
    }
    if (m_hwnd && IsWindow(m_hwnd)) {
        if (m_smallIcon) {
            SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, 0);
        }
        if (m_bigIcon) {
            SendMessageW(m_hwnd, WM_SETICON, ICON_BIG, 0);
        }
    }
    if (m_smallIcon) {
        DestroyIcon(m_smallIcon);
        m_smallIcon = nullptr;
    }
    if (m_bigIcon) {
        DestroyIcon(m_bigIcon);
        m_bigIcon = nullptr;
    }
    m_hwnd = nullptr;
    m_window.clear();
    m_titleBarItem.clear();
    m_commandPaletteItem.clear();
}

bool Win32WindowChrome::isPointInDraggableTitleBar(int screenX, int screenY)
{
    if (!m_window || !m_hwnd) {
        return false;
    }

    POINT clientPt{screenX, screenY};
    if (!ScreenToClient(m_hwnd, &clientPt)) {
        return false;
    }

    const qreal dpr = (m_window->devicePixelRatio() > 0.0) ? m_window->devicePixelRatio() : 1.0;
    const QPointF scenePt(static_cast<qreal>(clientPt.x) / dpr, static_cast<qreal>(clientPt.y) / dpr);

    if (!m_commandPaletteItem) {
        m_commandPaletteItem = m_window->findChild<QQuickItem*>(QStringLiteral("commandPaletteOverlay"));
    }
    if (m_commandPaletteItem && m_commandPaletteItem->isVisible()) {
        return false;
    }

    if (!m_titleBarItem) {
        m_titleBarItem = m_window->findChild<QQuickItem*>(QStringLiteral("customTitleBar"));
    }
    if (!m_titleBarItem || !m_titleBarItem->isVisible()) {
        return false;
    }

    const QPointF barPt = m_titleBarItem->mapFromScene(scenePt);
    if (!m_titleBarItem->contains(barPt)) {
        return false;
    }

    const QList<QQuickItem*> children = m_titleBarItem->findChildren<QQuickItem*>();
    for (QQuickItem* child : children) {
        if (!child || !child->isVisible()) {
            continue;
        }
        if (child->inherits("QQuickAbstractButton") || child->property("windowDragExclude").toBool()) {
            const QPointF childPt = child->mapFromScene(scenePt);
            if (child->contains(childPt)) {
                return false;
            }
        }
    }

    return true;
}

bool Win32WindowChrome::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result)
{
    if (!m_hwnd || !message || !result) {
        return false;
    }

    if (eventType != QByteArrayLiteral("windows_generic_MSG") &&
        eventType != QByteArrayLiteral("windows_dispatcher_MSG")) {
        return false;
    }

    auto* msg = static_cast<MSG*>(message);
    if (msg->hwnd != m_hwnd) {
        return false;
    }

    switch (msg->message) {
    case WM_ERASEBKGND:
        *result = 1;
        return true;

    case WM_NCCALCSIZE: {
        const bool isFullscreen = m_window && (m_window->windowStates() & Qt::WindowFullScreen);
        if (msg->wParam == TRUE && msg->lParam != 0) {
            if (!isFullscreen && IsZoomed(m_hwnd) != FALSE) {
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam);
                const UINT rawDpi = GetDpiForWindow(m_hwnd);
                const UINT dpi = (rawDpi > 0u) ? rawDpi : 96u;
                const int frameX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) +
                    GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                const int frameY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) +
                    GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                params->rgrc[0].left += frameX;
                params->rgrc[0].right -= frameX;
                params->rgrc[0].top += frameY;
                params->rgrc[0].bottom -= frameY;

                APPBARDATA abd{};
                abd.cbSize = sizeof(abd);
                if ((SHAppBarMessage(ABM_GETSTATE, &abd) & ABS_AUTOHIDE) != 0) {
                    HMONITOR monitor = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{};
                    mi.cbSize = sizeof(mi);
                    if (monitor && GetMonitorInfoW(monitor, &mi) != FALSE &&
                        EqualRect(&mi.rcMonitor, &mi.rcWork) != FALSE) {
                        params->rgrc[0].bottom -= 1;
                    }
                }
            }
        }
        *result = 0;
        return true;
    }

    case WM_NCHITTEST: {
        if (m_window && (m_window->windowStates() & Qt::WindowFullScreen)) {
            *result = HTCLIENT;
            return true;
        }
        const int x = GET_X_LPARAM(msg->lParam);
        const int y = GET_Y_LPARAM(msg->lParam);

        if (IsZoomed(m_hwnd) == FALSE) {
            RECT winRect{};
            if (GetWindowRect(m_hwnd, &winRect) != FALSE) {
                const UINT rawDpi = GetDpiForWindow(m_hwnd);
                const int dpi = static_cast<int>(rawDpi > 0u ? rawDpi : 96u);
                const int border = MulDiv(6, dpi, 96);
                const int topBorder = MulDiv(5, dpi, 96);

                const bool onLeft = (x >= winRect.left && x < (winRect.left + border));
                const bool onRight = (x < winRect.right && x >= (winRect.right - border));
                const bool onTop = (y >= winRect.top && y < (winRect.top + topBorder));
                const bool onBottom = (y < winRect.bottom && y >= (winRect.bottom - border));

                if (onTop && onLeft) {
                    *result = HTTOPLEFT;
                    return true;
                }
                if (onTop && onRight) {
                    *result = HTTOPRIGHT;
                    return true;
                }
                if (onBottom && onLeft) {
                    *result = HTBOTTOMLEFT;
                    return true;
                }
                if (onBottom && onRight) {
                    *result = HTBOTTOMRIGHT;
                    return true;
                }
                if (onLeft) {
                    *result = HTLEFT;
                    return true;
                }
                if (onRight) {
                    *result = HTRIGHT;
                    return true;
                }
                if (onTop) {
                    *result = HTTOP;
                    return true;
                }
                if (onBottom) {
                    *result = HTBOTTOM;
                    return true;
                }
            }
        }

        if (isPointInDraggableTitleBar(x, y)) {
            *result = HTCAPTION;
            return true;
        }

        *result = HTCLIENT;
        return true;
    }

    case WM_NCRBUTTONUP: {
        if (msg->wParam == HTCAPTION) {
            HMENU sysMenu = GetSystemMenu(m_hwnd, FALSE);
            if (sysMenu) {
                const bool zoomed = (IsZoomed(m_hwnd) != FALSE);
                EnableMenuItem(sysMenu, SC_RESTORE, MF_BYCOMMAND | (zoomed ? MF_ENABLED : MF_GRAYED));
                EnableMenuItem(sysMenu, SC_MOVE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
                EnableMenuItem(sysMenu, SC_SIZE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
                EnableMenuItem(sysMenu, SC_MINIMIZE, MF_BYCOMMAND | MF_ENABLED);
                EnableMenuItem(sysMenu, SC_MAXIMIZE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
                EnableMenuItem(sysMenu, SC_CLOSE, MF_BYCOMMAND | MF_ENABLED);

                const int x = GET_X_LPARAM(msg->lParam);
                const int y = GET_Y_LPARAM(msg->lParam);
                const UINT cmd = static_cast<UINT>(TrackPopupMenu(
                    sysMenu,
                    TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                    x,
                    y,
                    0,
                    m_hwnd,
                    nullptr));
                if (cmd != 0) {
                    PostMessageW(m_hwnd, WM_SYSCOMMAND, static_cast<WPARAM>(cmd), 0);
                }
            }
            *result = 0;
            return true;
        }
        break;
    }

    default:
        break;
    }

    return false;
}

#else

bool Win32WindowChrome::attach(QQuickWindow* window)
{
    Q_UNUSED(window);
    return false;
}

void Win32WindowChrome::syncWindowState(bool fullscreen)
{
    Q_UNUSED(fullscreen);
}

void Win32WindowChrome::detach()
{
}

#endif

}
