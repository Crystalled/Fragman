#include "capture/ScreenshotService.h"
#include "capture/ICaptureBackend.h"
#include "capture/ObsCommon.h"
#include "core/ConfigManager.h"
#ifdef __linux__
#include "core/LayerShell.h"
#endif

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCoreApplication>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <QWidget>
#include <QWindow>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#endif

namespace fragman {

class PortalScreenshotWaiter final : public QObject {
    Q_OBJECT

public:
    explicit PortalScreenshotWaiter(QEventLoop* loop, QObject* parent = nullptr)
        : QObject(parent)
        , m_loop(loop)
    {
    }

    bool received = false;
    uint responseCode = 2;
    QVariantMap results;

public slots:
    void onResponse(uint response, const QVariantMap& res)
    {
        received = true;
        responseCode = response;
        results = res;
        if (m_loop && m_loop->isRunning()) {
            m_loop->quit();
        }
    }

private:
    QEventLoop* m_loop = nullptr;
};

namespace {

constexpr int kMinSelectionPixels = 4;

class EncodedImageMimeData final : public QMimeData {
public:
    EncodedImageMimeData(QByteArray encoded, QString mimeType)
        : m_encoded(std::move(encoded))
        , m_mimeType(std::move(mimeType))
    {
    }

    QStringList formats() const override
    {
        return {QStringLiteral("application/x-qt-image"), m_mimeType};
    }

protected:
    QVariant retrieveData(const QString& mimeType, QMetaType) const override
    {
        if (mimeType == m_mimeType) {
            return m_encoded;
        }
        if (mimeType == QStringLiteral("application/x-qt-image")) {
            return QImage::fromData(m_encoded);
        }
        return {};
    }

private:
    QByteArray m_encoded;
    QString m_mimeType;
};

QString selectionHint()
{
    return ScreenshotService::tr("Alan seçmek için sürükle, tüm ekran için tıkla");
}

// The loop that waits for the user, if there is one.
QPointer<QEventLoop> g_waitingLoop;

void waitIn(QEventLoop& loop)
{
    g_waitingLoop = &loop;
    loop.exec();
    g_waitingLoop.clear();
}

#ifdef __linux__
std::atomic<quint64> g_portalTokenCounter{1};

bool isWaylandPlatform()
{
    return QGuiApplication::platformName().startsWith(QStringLiteral("wayland"), Qt::CaseInsensitive);
}

bool isX11Platform()
{
    return QGuiApplication::platformName() == QStringLiteral("xcb");
}

QImage createDimmedQtImage(const QImage& src)
{
    if (src.isNull()) {
        return {};
    }
    QImage dimmed = src.convertToFormat(QImage::Format_ARGB32);
    if (dimmed.isNull() || dimmed.width() <= 0 || dimmed.height() <= 0) {
        return {};
    }
    const int totalPixels = dimmed.width() * dimmed.height();
    auto* pixels = reinterpret_cast<std::uint32_t*>(dimmed.bits());
    for (int i = 0; i < totalPixels; ++i) {
        const std::uint32_t px = pixels[i];
        const std::uint32_t r = (((px >> 16) & 0xFFU) * 45U) / 100U;
        const std::uint32_t g = (((px >> 8) & 0xFFU) * 45U) / 100U;
        const std::uint32_t b = ((px & 0xFFU) * 45U) / 100U;
        pixels[i] = 0xFF000000U | (r << 16) | (g << 8) | b;
    }
    dimmed.setDevicePixelRatio(src.devicePixelRatio());
    return dimmed;
}

class QtRegionSelectorWidget final : public QWidget {
public:
    QtRegionSelectorWidget(const QImage& image, const QRect& bounds, QEventLoop& loop, bool clickable)
        : QWidget(nullptr, isX11Platform()
              ? Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool | Qt::BypassWindowManagerHint
              : Qt::Window | Qt::FramelessWindowHint)
        , m_baseImage(image)
        , m_dimImage(createDimmedQtImage(image))
        , m_loop(loop)
        , m_clickable(clickable)
    {
        setWindowTitle(QStringLiteral("Fragman"));
        setAttribute(Qt::WA_DeleteOnClose, false);
        setAttribute(Qt::WA_OpaquePaintEvent, true);
        setCursor(Qt::CrossCursor);
        setMouseTracking(true);
        setGeometry(bounds);
    }

    void open(QScreen* screen)
    {
        if (isX11Platform()) {
            show();
        } else {
            winId();
            if (layer_shell::cover(windowHandle(), screen)) {
                show();
            } else {
                windowHandle()->setScreen(screen);
                showFullScreen();
            }
        }
        raise();
        activateWindow();
        setFocus();
    }

    const QImage& picture() const { return m_baseImage; }
    bool clicked() const { return m_clicked; }

    QRect selectedPixels() const
    {
        return toPixels(m_selected).toRect().intersected(m_baseImage.rect());
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        if (!m_dimImage.isNull()) {
            p.drawImage(rect(), m_dimImage);
        } else {
            p.fillRect(rect(), QColor(0, 0, 0, 180));
        }

        const QRect sel = m_dragging
            ? ScreenshotService::normalizeSelectionRect(m_startPt, m_endPt, rect())
            : QRect();
        if (sel.isEmpty()) {
            if (m_clickable) {
                paintHint(p);
            }
            return;
        }

        const QRectF srcRect = toPixels(sel);
        p.drawImage(QRectF(sel), m_baseImage, srcRect);

        p.setPen(QPen(Qt::white, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(sel.adjusted(0, 0, -1, -1));

        const int pxW = qRound(srcRect.width());
        const int pxH = qRound(srcRect.height());
        const QString dimText = QStringLiteral("%1 \u00D7 %2").arg(pxW).arg(pxH);

        QFont pillFont = font();
        pillFont.setPixelSize(13);
        pillFont.setWeight(QFont::DemiBold);
        p.setFont(pillFont);
        const QFontMetrics fm(pillFont);
        const int pillW = std::max(112, fm.horizontalAdvance(dimText) + 18);
        const int pillH = 24;
        const int pillX = std::clamp(sel.x(), 0, std::max(0, width() - pillW));
        const int pillY = (sel.y() >= pillH + 6) ? (sel.y() - pillH - 6) : (sel.y() + 6);
        const QRect pillRect(pillX, pillY, pillW, pillH);

        p.setPen(Qt::NoPen);
        p.setBrush(QColor(13, 13, 13, 235));
        p.drawRoundedRect(pillRect, 4, 4);

        p.setPen(QColor(244, 244, 246));
        p.drawText(pillRect, Qt::AlignCenter, dimText);
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::RightButton) {
            m_loop.quit();
            event->accept();
            return;
        }
        if (event->button() == Qt::LeftButton) {
            m_dragging = true;
            m_startPt = event->position().toPoint();
            m_endPt = m_startPt;
            update();
            event->accept();
            return;
        }
        QWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (m_dragging) {
            m_endPt = event->position().toPoint();
            update();
            event->accept();
            return;
        }
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && m_dragging) {
            m_dragging = false;
            m_endPt = event->position().toPoint();
            const QRect normalized = ScreenshotService::normalizeSelectionRect(m_startPt, m_endPt, rect());
            if (!normalized.isEmpty()) {
                m_selected = normalized;
                m_loop.quit();
            } else if (m_clickable) {
                m_clicked = true;
                m_loop.quit();
            } else {
                update();
            }
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Escape) {
            m_loop.quit();
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

    void closeEvent(QCloseEvent* event) override
    {
        m_loop.quit();
        QWidget::closeEvent(event);
    }

private:
    void paintHint(QPainter& p) const
    {
        const QString text = selectionHint();
        QFont hintFont = font();
        hintFont.setPixelSize(14);
        hintFont.setWeight(QFont::DemiBold);
        p.setFont(hintFont);
        const int hintW = QFontMetrics(hintFont).horizontalAdvance(text) + 32;
        const QRect hintRect((width() - hintW) / 2, 32, hintW, 36);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(13, 13, 13, 235));
        p.drawRoundedRect(hintRect, 6, 6);
        p.setPen(QColor(244, 244, 246));
        p.drawText(hintRect, Qt::AlignCenter, text);
    }

    QRectF toPixels(const QRect& area) const
    {
        const qreal x = m_baseImage.width() / static_cast<qreal>(std::max(1, width()));
        const qreal y = m_baseImage.height() / static_cast<qreal>(std::max(1, height()));
        return {area.x() * x, area.y() * y, area.width() * x, area.height() * y};
    }

    QImage m_baseImage;
    QImage m_dimImage;
    QEventLoop& m_loop;
    QPoint m_startPt;
    QPoint m_endPt;
    QRect m_selected;
    bool m_dragging = false;
    bool m_clickable = false;
    bool m_clicked = false;
};

// The portal gives one picture of all screens together.
QImage screenPart(const QImage& desktop, const QScreen* screen)
{
    const QRect all = screen->virtualGeometry();
    const qreal scale = desktop.width() / static_cast<qreal>(std::max(1, all.width()));
    if (qAbs(desktop.height() - all.height() * scale) > 2.0 + scale) {
        return desktop;
    }
    const QRect area = screen->geometry().translated(-all.topLeft());
    const QRect pixels = QRectF(area.x() * scale, area.y() * scale, area.width() * scale, area.height() * scale).toRect();
    return pixels.contains(desktop.rect()) ? desktop : desktop.copy(pixels);
}

QImage selectOnScreens(const QImage& desktop, bool clickable = false, QPointer<QScreen>* chosen = nullptr)
{
    QEventLoop loop;
    std::vector<std::unique_ptr<QtRegionSelectorWidget>> selectors;
    std::vector<QPointer<QScreen>> targets;
    const QList<QScreen*> screens = QGuiApplication::screens();
    for (QScreen* screen : screens) {
        QImage part = screenPart(desktop, screen);
        part.setDevicePixelRatio(1.0);
        selectors.push_back(std::make_unique<QtRegionSelectorWidget>(part, screen->geometry(), loop, clickable));
        targets.emplace_back(screen);
        selectors.back()->open(screen);
    }
    if (selectors.empty()) {
        return {};
    }
    // The windows would be left on screens that are gone.
    QObject::connect(qGuiApp, &QGuiApplication::screenRemoved, &loop, &QEventLoop::quit);
    waitIn(loop);
    for (std::size_t i = 0; i < selectors.size(); ++i) {
        const QRect selected = selectors[i]->clicked() ? selectors[i]->picture().rect() : selectors[i]->selectedPixels();
        if (!selected.isEmpty()) {
            if (chosen) {
                *chosen = targets[i];
            }
            return selectors[i]->picture().copy(selected);
        }
    }
    return {};
}

#ifdef FRAGMAN_HAS_QT_DBUS
struct PortalCaptureOutcome {
    bool ok = false;
    bool cancelled = false;
    QImage image;
    QString errorMessage;
};

PortalCaptureOutcome captureViaPortal()
{
    PortalCaptureOutcome outcome;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        outcome.errorMessage = QStringLiteral("Session D-Bus is not connected.");
        return outcome;
    }

    // The KDE portal saves its picture there and fails when the folder is missing.
    QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));

    const QString handleToken = QStringLiteral("fragman_%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(g_portalTokenCounter.fetch_add(1));

    QString senderName = bus.baseService();
    if (senderName.startsWith(QLatin1Char(':'))) {
        senderName.remove(0, 1);
    }
    senderName.replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString expectedRequestPath =
        QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(senderName, handleToken);

    QEventLoop loop;
    PortalScreenshotWaiter waiter(&loop);

    const auto connectRequest = [&](const QString& reqPath) {
        return bus.connect(
            QStringLiteral("org.freedesktop.portal.Desktop"),
            reqPath,
            QStringLiteral("org.freedesktop.portal.Request"),
            QStringLiteral("Response"),
            &waiter,
            SLOT(onResponse(uint,QVariantMap)));
    };
    const auto disconnectRequest = [&](const QString& reqPath) {
        bus.disconnect(
            QStringLiteral("org.freedesktop.portal.Desktop"),
            reqPath,
            QStringLiteral("org.freedesktop.portal.Request"),
            QStringLiteral("Response"),
            &waiter,
            SLOT(onResponse(uint,QVariantMap)));
    };

    connectRequest(expectedRequestPath);
    const QDateTime requestedAt = QDateTime::currentDateTime();

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), handleToken);
    options.insert(QStringLiteral("interactive"), false);

    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.portal.Desktop"),
        QStringLiteral("/org/freedesktop/portal/desktop"),
        QStringLiteral("org.freedesktop.portal.Screenshot"),
        QStringLiteral("Screenshot"));
    call << QString() << options;

    QDBusPendingCallWatcher pending(bus.asyncCall(call, 5000));
    QObject::connect(&pending, &QDBusPendingCallWatcher::finished, &loop, &QEventLoop::quit);
    if (!pending.isFinished()) {
        waitIn(loop);
        if (!pending.isFinished()) {
            disconnectRequest(expectedRequestPath);
            outcome.cancelled = true;
            return outcome;
        }
    }
    const QDBusMessage reply = pending.reply();
    if (reply.type() == QDBusMessage::ErrorMessage) {
        disconnectRequest(expectedRequestPath);
        outcome.errorMessage = reply.errorMessage().isEmpty()
            ? QStringLiteral("org.freedesktop.portal.Screenshot call failed.")
            : reply.errorMessage();
        return outcome;
    }

    QString actualRequestPath;
    if (!reply.arguments().isEmpty()) {
        actualRequestPath = reply.arguments().first().value<QDBusObjectPath>().path();
        if (!actualRequestPath.isEmpty() && actualRequestPath != expectedRequestPath) {
            connectRequest(actualRequestPath);
        }
    }

    QTimer timeoutTimer;
    timeoutTimer.setSingleShot(true);
    QObject::connect(&timeoutTimer, &QTimer::timeout, &loop, &QEventLoop::quit);
    // The first time the desktop asks for permission.
    timeoutTimer.start(120000);

    if (!waiter.received) {
        waitIn(loop);
    }
    const bool timedOut = !timeoutTimer.isActive();
    timeoutTimer.stop();

    disconnectRequest(expectedRequestPath);
    if (!actualRequestPath.isEmpty() && actualRequestPath != expectedRequestPath) {
        disconnectRequest(actualRequestPath);
    }

    if (!waiter.received && !timedOut) {
        outcome.cancelled = true;
        return outcome;
    }
    if (!waiter.received) {
        outcome.errorMessage = QStringLiteral("Screenshot portal timed out.");
        return outcome;
    }
    if (waiter.responseCode == 1) {
        outcome.cancelled = true;
        return outcome;
    }
    if (waiter.responseCode != 0) {
        outcome.errorMessage = QStringLiteral("Screenshot portal failed with code %1.").arg(waiter.responseCode);
        return outcome;
    }

    const QString uriStr = waiter.results.value(QStringLiteral("uri")).toString();
    const QString localPath = QUrl(uriStr).toLocalFile();
    if (localPath.isEmpty()) {
        outcome.errorMessage = QStringLiteral("Screenshot portal returned an empty URI.");
        return outcome;
    }

    QImage img(localPath);
    if (!img.isNull() && QFileInfo(localPath).lastModified() >= requestedAt.addSecs(-1)) {
        QFile::remove(localPath);
    }

    if (img.isNull()) {
        outcome.errorMessage = QStringLiteral("Failed to load screenshot returned by portal.");
        return outcome;
    }

    outcome.ok = true;
    outcome.image = std::move(img);
    return outcome;
}
#endif
#endif

#ifdef _WIN32
struct GdiSelectorState {
    HBITMAP baseBitmap = nullptr;
    HBITMAP dimBitmap = nullptr;
    HDC backDc = nullptr;
    HBITMAP backBmp = nullptr;
    HGDIOBJ oldBack = nullptr;
    HDC srcDc = nullptr;
    HGDIOBJ oldSrc = nullptr;
    HPEN borderPen = nullptr;
    HBRUSH pillBrush = nullptr;
    HFONT dimFont = nullptr;
    QRect virtualBounds;
    QPoint startPt;
    QPoint endPt;
    bool dragging = false;
    bool accepted = false;
    bool cancelled = false;
    bool done = false;
    bool clickable = false;
    bool clicked = false;
    std::wstring hint;
};

HBITMAP createDimmedBitmap(HDC refDc, const QImage& src)
{
    if (!refDc || src.isNull()) {
        return nullptr;
    }
    QImage dimmed = src.convertToFormat(QImage::Format_ARGB32);
    if (dimmed.isNull() || dimmed.width() <= 0 || dimmed.height() <= 0) {
        return nullptr;
    }
    const int totalPixels = dimmed.width() * dimmed.height();
    auto* pixels = reinterpret_cast<std::uint32_t*>(dimmed.bits());
    for (int i = 0; i < totalPixels; ++i) {
        const std::uint32_t px = pixels[i];
        const std::uint32_t r = (((px >> 16) & 0xFFU) * 45U) / 100U;
        const std::uint32_t g = (((px >> 8) & 0xFFU) * 45U) / 100U;
        const std::uint32_t b = ((px & 0xFFU) * 45U) / 100U;
        pixels[i] = 0xFF000000U | (r << 16) | (g << 8) | b;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = dimmed.width();
    bmi.bmiHeader.biHeight = -dimmed.height();
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(refDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) {
        std::memcpy(bits, dimmed.constBits(), static_cast<std::size_t>(dimmed.sizeInBytes()));
    }
    return bmp;
}

HBITMAP createColorBitmap(HDC refDc, const QImage& src)
{
    if (!refDc || src.isNull()) {
        return nullptr;
    }
    QImage argb = src.convertToFormat(QImage::Format_ARGB32);
    if (argb.isNull() || argb.width() <= 0 || argb.height() <= 0) {
        return nullptr;
    }
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = argb.width();
    bmi.bmiHeader.biHeight = -argb.height();
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(refDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) {
        std::memcpy(bits, argb.constBits(), static_cast<std::size_t>(argb.sizeInBytes()));
    }
    return bmp;
}

LRESULT CALLBACK regionOverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* state = reinterpret_cast<GdiSelectorState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE && state) {
            state->cancelled = true;
            state->done = true;
            PostMessageW(hwnd, WM_NULL, 0, 0);
            return 0;
        }
        break;
    case WM_RBUTTONDOWN:
        if (state) {
            state->cancelled = true;
            state->done = true;
            PostMessageW(hwnd, WM_NULL, 0, 0);
            return 0;
        }
        break;
    case WM_CLOSE:
        if (state) {
            state->cancelled = true;
            state->done = true;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (state) {
            if (!state->accepted) {
                state->cancelled = true;
            }
            state->done = true;
        }
        return 0;
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        if (state && state->dragging) {
            state->dragging = false;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (state) {
            SetCapture(hwnd);
            state->dragging = true;
            state->startPt = QPoint(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            state->endPt = state->startPt;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (state && state->dragging) {
            state->endPt = QPoint(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (state && state->dragging) {
            ReleaseCapture();
            state->dragging = false;
            state->endPt = QPoint(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            const QRect localBounds(0, 0, state->virtualBounds.width(), state->virtualBounds.height());
            const QRect normalized = ScreenshotService::normalizeSelectionRect(state->startPt, state->endPt, localBounds);
            if (!normalized.isEmpty()) {
                state->accepted = true;
                state->done = true;
                PostMessageW(hwnd, WM_NULL, 0, 0);
            } else if (state->clickable) {
                state->clicked = true;
                state->done = true;
                PostMessageW(hwnd, WM_NULL, 0, 0);
            } else {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        if (state && state->dimBitmap && state->baseBitmap && state->backDc && state->srcDc) {
            const int w = state->virtualBounds.width();
            const int h = state->virtualBounds.height();

            SelectObject(state->srcDc, state->dimBitmap);
            BitBlt(state->backDc, 0, 0, w, h, state->srcDc, 0, 0, SRCCOPY);

            const QRect localBounds(0, 0, w, h);
            const QRect sel = state->dragging
                ? ScreenshotService::normalizeSelectionRect(state->startPt, state->endPt, localBounds)
                : QRect();

            if (!sel.isEmpty()) {
                SelectObject(state->srcDc, state->baseBitmap);
                BitBlt(state->backDc, sel.x(), sel.y(), sel.width(), sel.height(), state->srcDc, sel.x(), sel.y(), SRCCOPY);

                HGDIOBJ oldPen = state->borderPen ? SelectObject(state->backDc, state->borderPen) : nullptr;
                HGDIOBJ oldBrush = SelectObject(state->backDc, GetStockObject(HOLLOW_BRUSH));
                Rectangle(state->backDc, sel.x(), sel.y(), sel.x() + sel.width(), sel.y() + sel.height());
                SelectObject(state->backDc, oldBrush);
                if (oldPen) {
                    SelectObject(state->backDc, oldPen);
                }

                const QString dimText = QStringLiteral("%1 \u00D7 %2").arg(sel.width()).arg(sel.height());
                const std::wstring dimWide = dimText.toStdWString();
                const int pillW = 112;
                const int pillH = 24;
                const int pillX = sel.x();
                const int pillY = (sel.y() >= pillH + 6) ? (sel.y() - pillH - 6) : (sel.y() + 6);

                RECT pillRect{pillX, pillY, pillX + pillW, pillY + pillH};
                if (state->pillBrush) {
                    FillRect(state->backDc, &pillRect, state->pillBrush);
                }

                SetBkMode(state->backDc, TRANSPARENT);
                SetTextColor(state->backDc, RGB(244, 244, 246));
                HGDIOBJ oldFont = state->dimFont ? SelectObject(state->backDc, state->dimFont) : nullptr;
                DrawTextW(state->backDc, dimWide.c_str(), static_cast<int>(dimWide.size()), &pillRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                if (oldFont) {
                    SelectObject(state->backDc, oldFont);
                }
            } else if (state->clickable) {
                HGDIOBJ oldFont = state->dimFont ? SelectObject(state->backDc, state->dimFont) : nullptr;
                const int length = static_cast<int>(state->hint.size());
                SIZE text{};
                GetTextExtentPoint32W(state->backDc, state->hint.c_str(), length, &text);
                const int centerX = GetSystemMetrics(SM_CXSCREEN) / 2 - state->virtualBounds.x();
                const int top = 32 - state->virtualBounds.y();
                RECT hintRect{centerX - text.cx / 2 - 16, top, centerX + text.cx / 2 + 16, top + 36};
                if (state->pillBrush) {
                    FillRect(state->backDc, &hintRect, state->pillBrush);
                }
                SetBkMode(state->backDc, TRANSPARENT);
                SetTextColor(state->backDc, RGB(244, 244, 246));
                DrawTextW(state->backDc, state->hint.c_str(), length, &hintRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                if (oldFont) {
                    SelectObject(state->backDc, oldFont);
                }
            }

            BitBlt(hdc, 0, 0, w, h, state->backDc, 0, 0, SRCCOPY);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, IDC_CROSS));
        return TRUE;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
#endif

}

ScreenshotService::ScreenshotService(
    ConfigManager* config,
    ICaptureBackend* backend,
    QObject* parent)
    : QObject(parent)
    , m_config(config)
    , m_backend(backend)
{
}

void ScreenshotService::setFrameProvider(FrameProvider provider)
{
    m_frameProvider = std::move(provider);
}

QRect ScreenshotService::normalizeSelectionRect(const QPoint& start, const QPoint& end, const QRect& bounds)
{
    const int left = std::min(start.x(), end.x());
    const int top = std::min(start.y(), end.y());
    const int right = std::max(start.x(), end.x());
    const int bottom = std::max(start.y(), end.y());

    QRect rect(left, top, right - left, bottom - top);
    if (bounds.isValid()) {
        rect = rect.intersected(bounds);
    }
    if (rect.width() < kMinSelectionPixels || rect.height() < kMinSelectionPixels) {
        return {};
    }
    return rect;
}

QPair<QString, QString> ScreenshotService::resolveFormatAndExtension(const QString& configuredFormat)
{
    const QString lower = configuredFormat.trimmed().toLower();
    if (lower == QStringLiteral("webp")) {
        return {QStringLiteral("WEBP"), QStringLiteral("webp")};
    }
    if (lower == QStringLiteral("jpg") || lower == QStringLiteral("jpeg")) {
        return {QStringLiteral("JPEG"), QStringLiteral("jpg")};
    }
    return {QStringLiteral("PNG"), QStringLiteral("png")};
}

QImage ScreenshotService::grabVirtualDesktop(QRect* virtualBoundsOut) const
{
    if (m_frameProvider) {
        QImage provided = m_frameProvider();
        if (virtualBoundsOut && !provided.isNull()) {
            *virtualBoundsOut = QRect(0, 0, provided.width(), provided.height());
        }
        return provided;
    }

#ifdef _WIN32
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 0 || vh <= 0) {
        return {};
    }
    if (virtualBoundsOut) {
        *virtualBoundsOut = QRect(vx, vy, vw, vh);
    }

    HDC screenDc = GetDC(nullptr);
    if (!screenDc) {
        return {};
    }
    HDC memDc = CreateCompatibleDC(screenDc);
    if (!memDc) {
        ReleaseDC(nullptr, screenDc);
        return {};
    }
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = vw;
    bmi.bmiHeader.biHeight = -vh;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    QImage out;
    if (dib && bits) {
        HGDIOBJ oldObj = SelectObject(memDc, dib);
        if (BitBlt(memDc, 0, 0, vw, vh, screenDc, vx, vy, SRCCOPY | CAPTUREBLT)) {
            out = QImage(static_cast<const uchar*>(bits), vw, vh, QImage::Format_RGB32).copy();
        }
        SelectObject(memDc, oldObj);
        DeleteObject(dib);
    }
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    return out;
#elif defined(__linux__)
    if (isWaylandPlatform()) {
#ifdef FRAGMAN_HAS_QT_DBUS
        const PortalCaptureOutcome portal = captureViaPortal();
        if (portal.ok && virtualBoundsOut && !portal.image.isNull()) {
            *virtualBoundsOut = QRect(0, 0, portal.image.width(), portal.image.height());
        }
        return portal.image;
#else
        return {};
#endif
    }

    const QList<QScreen*> screens = QGuiApplication::screens();
    if (screens.isEmpty()) {
        return {};
    }

    QRect virtualRect;
    qreal maxDpr = 1.0;
    for (QScreen* s : screens) {
        if (!s) {
            continue;
        }
        virtualRect = virtualRect.united(s->geometry());
        maxDpr = std::max(maxDpr, s->devicePixelRatio());
    }
    if (!virtualRect.isValid() || virtualRect.isEmpty()) {
        return {};
    }

    if (isX11Platform() && screens.size() > 1) {
        const int pxW = std::max(1, qRound(virtualRect.width() * maxDpr));
        const int pxH = std::max(1, qRound(virtualRect.height() * maxDpr));
        QImage canvas(pxW, pxH, QImage::Format_ARGB32_Premultiplied);
        canvas.setDevicePixelRatio(maxDpr);
        canvas.fill(Qt::black);

        QPainter painter(&canvas);
        for (QScreen* s : screens) {
            if (!s) {
                continue;
            }
            const QPixmap pm = s->grabWindow(0);
            if (!pm.isNull()) {
                const QRect targetRect(s->geometry().topLeft() - virtualRect.topLeft(), s->geometry().size());
                painter.drawPixmap(targetRect, pm);
            }
        }
        painter.end();

        if (virtualBoundsOut) {
            *virtualBoundsOut = virtualRect;
        }
        return canvas;
    }

    QScreen* primary = QGuiApplication::primaryScreen();
    if (!primary) {
        primary = screens.first();
    }
    const QPixmap pm = primary->grabWindow(0);
    QImage img = pm.toImage();
    if (virtualBoundsOut && !img.isNull()) {
        if (isX11Platform()) {
            *virtualBoundsOut = primary->geometry();
        } else {
            *virtualBoundsOut = QRect(0, 0, img.width(), img.height());
        }
    }
    return img;
#else
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        return {};
    }
    const QPixmap pm = screen->grabWindow(0);
    QImage img = pm.toImage();
    if (virtualBoundsOut && !img.isNull()) {
        *virtualBoundsOut = QRect(0, 0, img.width(), img.height());
    }
    return img;
#endif
}

QRect ScreenshotService::runNativeRegionSelector(
    const QImage& desktopImage, const QRect& virtualBounds, bool* clicked) const
{
#ifdef _WIN32
    if (desktopImage.isNull() || virtualBounds.isEmpty()) {
        return {};
    }

    const wchar_t* kClassName = L"FragmanGdiRegionSelector";
    const HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    if (!GetClassInfoExW(hInst, kClassName, &wc)) {
        wc.lpfnWndProc = regionOverlayWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);
    }

    HDC refDc = GetDC(nullptr);
    GdiSelectorState state;
    if (refDc) {
        state.baseBitmap = createColorBitmap(refDc, desktopImage);
        state.dimBitmap = createDimmedBitmap(refDc, desktopImage);
        ReleaseDC(nullptr, refDc);
    }
    state.virtualBounds = virtualBounds;
    state.clickable = clicked != nullptr;
    state.hint = selectionHint().toStdWString();

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kClassName,
        L"",
        WS_POPUP | WS_VISIBLE,
        virtualBounds.x(),
        virtualBounds.y(),
        virtualBounds.width(),
        virtualBounds.height(),
        nullptr,
        nullptr,
        hInst,
        nullptr);

    QRect selected;
    if (hwnd) {
        HDC initDc = GetDC(hwnd);
        if (initDc) {
            state.backDc = CreateCompatibleDC(initDc);
            state.backBmp = CreateCompatibleBitmap(initDc, virtualBounds.width(), virtualBounds.height());
            if (state.backDc && state.backBmp) {
                state.oldBack = SelectObject(state.backDc, state.backBmp);
            }
            state.srcDc = CreateCompatibleDC(initDc);
            if (state.srcDc && state.dimBitmap) {
                state.oldSrc = SelectObject(state.srcDc, state.dimBitmap);
            }
            ReleaseDC(hwnd, initDc);
        }
        state.borderPen = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
        state.pillBrush = CreateSolidBrush(RGB(13, 13, 13));
        state.dimFont = CreateFontW(
            15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);

        MSG msg{};
        while (!state.done) {
            const BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
            if (gm == 0) {
                state.cancelled = true;
                PostQuitMessage(static_cast<int>(msg.wParam));
                break;
            }
            if (gm < 0) {
                state.cancelled = true;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        if (state.accepted && !state.cancelled) {
            const QRect localBounds(0, 0, virtualBounds.width(), virtualBounds.height());
            selected = normalizeSelectionRect(state.startPt, state.endPt, localBounds);
        }
        if (clicked) {
            *clicked = state.clicked;
        }
        if (IsWindow(hwnd)) {
            DestroyWindow(hwnd);
        }
    }

    if (state.backDc) {
        if (state.oldBack) {
            SelectObject(state.backDc, state.oldBack);
        }
        DeleteDC(state.backDc);
    }
    if (state.backBmp) {
        DeleteObject(state.backBmp);
    }
    if (state.srcDc) {
        if (state.oldSrc) {
            SelectObject(state.srcDc, state.oldSrc);
        }
        DeleteDC(state.srcDc);
    }
    if (state.borderPen) {
        DeleteObject(state.borderPen);
    }
    if (state.pillBrush) {
        DeleteObject(state.pillBrush);
    }
    if (state.dimFont) {
        DeleteObject(state.dimFont);
    }
    if (state.baseBitmap) {
        DeleteObject(state.baseBitmap);
    }
    if (state.dimBitmap) {
        DeleteObject(state.dimBitmap);
    }
    return selected;
#elif defined(__linux__)
    if (desktopImage.isNull() || virtualBounds.isEmpty()) {
        return {};
    }
    if (!isX11Platform() || !qobject_cast<QApplication*>(QCoreApplication::instance())) {
        return {};
    }
    QEventLoop loop;
    QtRegionSelectorWidget selector(desktopImage, virtualBounds, loop, clicked != nullptr);
    selector.open(nullptr);
    waitIn(loop);
    if (clicked) {
        *clicked = selector.clicked();
    }
    return selector.selectedPixels();
#else
    (void)desktopImage;
    (void)virtualBounds;
    (void)clicked;
    return {};
#endif
}

void ScreenshotService::cancel()
{
    if (g_waitingLoop) {
        g_waitingLoop->quit();
    }
}

QString ScreenshotService::buildScreenshotPath(const QString& gameName, const QString& extension) const
{
    const QString outDir = m_config ? m_config->outputDirectory() : QDir::tempPath();
    const QString tmpl = m_config
        ? m_config->value(QStringLiteral("storage"), QStringLiteral("filenameTemplate"), QStringLiteral("{game}_{date}_{time}")).toString()
        : QStringLiteral("{game}_{date}_{time}");

    const QDateTime now = QDateTime::currentDateTime();
    const QString dateStr = now.toString(QStringLiteral("yyyy-MM-dd"));
    const QString timeStr = now.toString(QStringLiteral("HH-mm-ss-zzz"));

    const QString safeGame = QString::fromStdString(
        obs_common::sanitizeFilenameComponent(gameName.toStdString()));

    QString pattern = tmpl.isEmpty() ? QStringLiteral("{game}_{date}_{time}") : tmpl;
    pattern.replace(QStringLiteral("{game}"), safeGame);
    pattern.replace(QStringLiteral("{date}"), dateStr);
    pattern.replace(QStringLiteral("{time}"), timeStr);
    pattern = QString::fromStdString(obs_common::sanitizeFilenameComponent(pattern.toStdString()));

    QDir dir(QDir(outDir).filePath(QStringLiteral("Screenshots")));
    dir.mkpath(QStringLiteral("."));
    return dir.filePath(pattern + QLatin1Char('.') + extension);
}

ScreenshotService::CaptureResult ScreenshotService::runCapture(
    const std::function<CaptureResult(const ActiveWindowInfo&)>& capture)
{
    if (m_captureInProgress) {
        CaptureResult busy;
        busy.cancelled = true;
        busy.errorMessage = QStringLiteral("A screenshot is already in progress.");
        return busy;
    }
    m_captureInProgress = true;
    const auto finished = qScopeGuard([this] { m_captureInProgress = false; });
    const ActiveWindowInfo winInfo = m_backend ? m_backend->getActiveWindow() : ActiveWindowInfo{};
    CaptureResult result = capture(winInfo);
    if (result.ok) {
        emit screenshotCaptured(result);
    }
    return result;
}

ScreenshotService::CaptureResult ScreenshotService::saveImage(const QImage& image, const ActiveWindowInfo& winInfo)
{
    CaptureResult result;
    if (image.isNull()) {
        result.errorMessage = QStringLiteral("Captured image is empty.");
        return result;
    }

    QString rawGame = QString::fromStdString(winInfo.processName);
    if (rawGame.isEmpty()) {
        rawGame = QString::fromStdString(winInfo.title);
    }
    if (rawGame.isEmpty()) {
        rawGame = QStringLiteral("Desktop");
    } else {
        rawGame = QFileInfo(rawGame).completeBaseName();
        if (rawGame.isEmpty()) {
            rawGame = QStringLiteral("Desktop");
        }
    }

    const QString configuredFormat = m_config
        ? m_config->value(QStringLiteral("screenshot"), QStringLiteral("format"), QStringLiteral("png")).toString()
        : QStringLiteral("png");
    const int quality = m_config
        ? std::clamp(m_config->value(QStringLiteral("screenshot"), QStringLiteral("quality"), 92).toInt(), 10, 100)
        : 92;
    const bool autoCopy = m_config
        ? m_config->value(QStringLiteral("screenshot"), QStringLiteral("autoCopyToClipboard"), true).toBool()
        : true;

    const auto [qtFormat, ext] = resolveFormatAndExtension(configuredFormat);
    const QString targetPath = buildScreenshotPath(rawGame, ext);

    const QByteArray fmtBytes = qtFormat.toLatin1();
    const int qtQuality = (ext == QStringLiteral("png")) ? -1 : quality;
    if (!image.save(targetPath, fmtBytes.constData(), qtQuality)) {
        QFile::remove(targetPath);
        result.errorMessage = QStringLiteral("Failed to write screenshot image: %1").arg(targetPath);
        return result;
    }

    if (autoCopy) {
        if (QClipboard* clipboard = QGuiApplication::clipboard()) {
            QFile saved(targetPath);
            if (saved.open(QIODevice::ReadOnly)) {
                clipboard->setMimeData(new EncodedImageMimeData(
                    saved.readAll(), QStringLiteral("image/") + qtFormat.toLower()));
            }
        }
    }

    const QFileInfo fi(targetPath);
    result.ok = true;
    result.filePath = fi.absoluteFilePath();
    result.format = ext;
    result.width = image.width();
    result.height = image.height();
    result.fileSizeBytes = fi.size();
    result.gameName = rawGame;
    result.windowTitle = QString::fromStdString(winInfo.title);
    return result;
}

ScreenshotService::CaptureResult ScreenshotService::captureFullscreen()
{
    return runCapture([this](const ActiveWindowInfo& winInfo) -> CaptureResult {
#ifdef __linux__
        if (!m_frameProvider && isWaylandPlatform()) {
#ifdef FRAGMAN_HAS_QT_DBUS
            const PortalCaptureOutcome portal = captureViaPortal();
            if (portal.cancelled) {
                CaptureResult cancelled;
                cancelled.cancelled = true;
                return cancelled;
            }
            if (!portal.ok) {
                CaptureResult err;
                err.errorMessage = portal.errorMessage;
                return err;
            }
            return saveImage(portal.image, winInfo);
#else
            CaptureResult err;
            err.errorMessage = QStringLiteral("Qt6::DBus is required for Wayland portal screenshots.");
            return err;
#endif
        }
#endif

        QRect bounds;
        const QImage desktop = grabVirtualDesktop(&bounds);
        return saveImage(desktop, winInfo);
    });
}

ScreenshotService::EditShot ScreenshotService::grabForEditing()
{
    EditShot shot;
    if (m_captureInProgress) {
        shot.cancelled = true;
        return shot;
    }
    m_captureInProgress = true;
    const auto finished = qScopeGuard([this] { m_captureInProgress = false; });
    const ActiveWindowInfo window = m_backend ? m_backend->getActiveWindow() : ActiveWindowInfo{};
    m_editedProcess = QString::fromStdString(window.processName);
    m_editedTitle = QString::fromStdString(window.title);
    shot.screen = activeScreen();
    QRect bounds;
    QImage image = grabVirtualDesktop(&bounds);
    if (image.isNull() || m_frameProvider) {
        shot.image = image;
        return shot;
    }

#ifdef __linux__
    if (isWaylandPlatform()) {
        shot.image = selectOnScreens(image, true, &shot.screen);
        shot.cancelled = shot.image.isNull();
        return shot;
    }
#endif

    bool clicked = false;
    const QRect selected = runNativeRegionSelector(image, bounds, &clicked);
    const qreal scale = image.devicePixelRatio();
    image.setDevicePixelRatio(1.0);
    shot.screen = activeScreen();
    if (!selected.isEmpty()) {
        shot.image = image.copy(selected);
        return shot;
    }
    if (!clicked) {
        shot.cancelled = true;
        return shot;
    }

    QRect screenArea;
#ifdef _WIN32
    (void)scale;
    POINT pointer{};
    GetCursorPos(&pointer);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(MonitorFromPoint(pointer, MONITOR_DEFAULTTOPRIMARY), &info)) {
        screenArea = QRect(QPoint(info.rcMonitor.left, info.rcMonitor.top),
                           QPoint(info.rcMonitor.right - 1, info.rcMonitor.bottom - 1)).translated(-bounds.topLeft());
    }
#else
    if (shot.screen) {
        const QRect area = shot.screen->geometry().translated(-bounds.topLeft());
        screenArea = QRect((QPointF(area.topLeft()) * scale).toPoint(), (QSizeF(area.size()) * scale).toSize());
    }
#endif
    screenArea = screenArea.intersected(image.rect());
    shot.image = screenArea.isEmpty() ? image : image.copy(screenArea);
    return shot;
}

QScreen* ScreenshotService::activeScreen()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
    if (isWaylandPlatform()) {
        const QDBusMessage reply = QDBusConnection::sessionBus().call(
            QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/KWin"),
                                           QStringLiteral("org.kde.KWin"), QStringLiteral("activeOutputName")),
            QDBus::Block, 300);
        const QString name = reply.arguments().value(0).toString();
        for (QScreen* screen : QGuiApplication::screens()) {
            if (reply.type() == QDBusMessage::ReplyMessage && screen->name() == name) {
                return screen;
            }
        }
    }
#endif
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    return screen ? screen : QGuiApplication::primaryScreen();
}

ScreenshotService::CaptureResult ScreenshotService::saveEdited(const QImage& image)
{
    ActiveWindowInfo window;
    window.processName = m_editedProcess.toStdString();
    window.title = m_editedTitle.toStdString();
    CaptureResult result = saveImage(image, window);
    if (result.ok) {
        emit screenshotCaptured(result);
    }
    return result;
}

void ScreenshotService::copyImage(const QImage& image)
{
    QByteArray encoded;
    QBuffer buffer(&encoded);
    if (buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "PNG")) {
        QGuiApplication::clipboard()->setMimeData(new EncodedImageMimeData(encoded, QStringLiteral("image/png")));
    }
}

ScreenshotService::CaptureResult ScreenshotService::captureRegion()
{
    return runCapture([this](const ActiveWindowInfo& winInfo) -> CaptureResult {
#ifdef __linux__
        if (!m_frameProvider && isWaylandPlatform()) {
#ifdef FRAGMAN_HAS_QT_DBUS
            const PortalCaptureOutcome portal = captureViaPortal();
            if (portal.cancelled) {
                CaptureResult cancelled;
                cancelled.cancelled = true;
                return cancelled;
            }
            if (!portal.ok) {
                CaptureResult err;
                err.errorMessage = portal.errorMessage;
                return err;
            }
            const QImage selected = selectOnScreens(portal.image);
            if (selected.isNull()) {
                CaptureResult cancelled;
                cancelled.cancelled = true;
                return cancelled;
            }
            return saveImage(selected, winInfo);
#else
            CaptureResult err;
            err.errorMessage = QStringLiteral("Qt6::DBus is required for Wayland portal screenshots.");
            return err;
#endif
        }
#endif

        QRect bounds;
        const QImage desktop = grabVirtualDesktop(&bounds);
        if (desktop.isNull()) {
            CaptureResult err;
            err.errorMessage = QStringLiteral("Failed to capture virtual desktop.");
            return err;
        }

#ifdef _WIN32
        const QRect localRegion = runNativeRegionSelector(desktop, bounds);
        if (localRegion.isEmpty()) {
            CaptureResult cancelled;
            cancelled.cancelled = true;
            return cancelled;
        }
        return saveImage(desktop.copy(localRegion), winInfo);
#elif defined(__linux__)
        if (isX11Platform()) {
            const QRect localRegion = runNativeRegionSelector(desktop, bounds);
            if (localRegion.isEmpty()) {
                CaptureResult cancelled;
                cancelled.cancelled = true;
                return cancelled;
            }
            return saveImage(desktop.copy(localRegion), winInfo);
        }
        return saveImage(desktop, winInfo);
#else
        return saveImage(desktop, winInfo);
#endif
    });
}

ScreenshotService::CaptureResult ScreenshotService::captureRegion(const QRect& regionOverride)
{
    return runCapture([&](const ActiveWindowInfo& winInfo) -> CaptureResult {
        QRect bounds;
        const QImage desktop = grabVirtualDesktop(&bounds);
        if (desktop.isNull()) {
            CaptureResult err;
            err.errorMessage = QStringLiteral("Failed to capture virtual desktop.");
            return err;
        }

        const QRect localBounds(0, 0, desktop.width(), desktop.height());
        const QPoint endPt(regionOverride.x() + regionOverride.width(), regionOverride.y() + regionOverride.height());
        const QRect normalized = normalizeSelectionRect(regionOverride.topLeft(), endPt, localBounds);
        if (normalized.isEmpty()) {
            CaptureResult cancelled;
            cancelled.cancelled = true;
            return cancelled;
        }
        return saveImage(desktop.copy(normalized), winInfo);
    });
}

}

#include "ScreenshotService.moc"
