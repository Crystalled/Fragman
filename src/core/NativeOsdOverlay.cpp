#include "core/NativeOsdOverlay.h"

#include "core/ConfigManager.h"
#ifdef __linux__
#include "core/LinuxOsdOverlay.h"
#endif

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <QPen>
#include <QRect>
#include <QRectF>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#endif

namespace clipstudio {

namespace {

#ifdef _WIN32
constexpr int kEnterDurationMs = 165;
constexpr int kReplaceDurationMs = 110;
constexpr int kExitDurationMs = 140;
constexpr int kAnimTickMs = 16;
constexpr int kHoldTickMs = 40;
constexpr qreal kCornerMarginLogical = 18.0;

qreal easeOutCubic(qreal t)
{
    const qreal u = 1.0 - std::clamp(t, 0.0, 1.0);
    return 1.0 - (u * u * u);
}

qreal easeInCubic(qreal t)
{
    const qreal c = std::clamp(t, 0.0, 1.0);
    return c * c * c;
}
#endif

struct KindColors {
    QColor tile;
    QColor ink;
};

KindColors colorsForKind(const QString& kind)
{
    if (kind == QStringLiteral("record") || kind == QStringLiteral("error")) {
        return {QColor(208, 0, 0), QColor(255, 255, 255)};
    }
    if (kind == QStringLiteral("warning")) {
        return {QColor(255, 157, 66), QColor(33, 15, 0)};
    }
    if (kind == QStringLiteral("replay_off") || kind == QStringLiteral("info")) {
        return {QColor(58, 58, 63), QColor(255, 255, 255)};
    }
    return {QColor(255, 216, 74), QColor(28, 21, 0)};
}

QColor progressColorForKind(const QString& kind)
{
    return kind == QStringLiteral("record") || kind == QStringLiteral("error") ? QColor(255, 75, 75) : QColor(255, 216, 74);
}

void drawSemanticGlyph(QPainter& p, const QRectF& badgeRect, const QString& kind, const QColor& ink, qreal scale)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    const QPointF c = badgeRect.center();
    const qreal r = badgeRect.width() * 0.29;
    QPen strokePen(ink, std::max(1.3, 1.75 * scale), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);

    if (kind == QStringLiteral("replay") || kind == QStringLiteral("replay_off")) {
        const QRectF arcRect(c.x() - r, c.y() - r, r * 2.0, r * 2.0);
        p.setPen(strokePen);
        p.setBrush(Qt::NoBrush);
        p.drawArc(arcRect, 30 * 16, 130 * 16);
        p.drawArc(arcRect, 210 * 16, 130 * 16);

        const qreal tip = 2.6 * scale;
        const qreal rOut = r;
        const QPointF pTop(c.x() - rOut * 0.86, c.y() - rOut * 0.48);
        QPolygonF arrow1;
        arrow1 << pTop
               << QPointF(pTop.x() - tip * 0.2, pTop.y() - tip * 0.95)
               << QPointF(pTop.x() + tip * 0.85, pTop.y() - tip * 0.15);
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawPolygon(arrow1);

        const QPointF pBot(c.x() + rOut * 0.86, c.y() + rOut * 0.48);
        QPolygonF arrow2;
        arrow2 << pBot
               << QPointF(pBot.x() + tip * 0.2, pBot.y() + tip * 0.95)
               << QPointF(pBot.x() - tip * 0.85, pBot.y() + tip * 0.15);
        p.drawPolygon(arrow2);

        if (kind == QStringLiteral("replay_off")) {
            p.drawEllipse(c, r * 0.24, r * 0.24);
            QPen slashPen(QColor(255, 75, 75), std::max(1.5, 1.85 * scale), Qt::SolidLine, Qt::RoundCap);
            p.setPen(slashPen);
            p.drawLine(QPointF(c.x() - r * 0.95, c.y() + r * 0.95),
                       QPointF(c.x() + r * 0.95, c.y() - r * 0.95));
        } else {
            p.drawEllipse(c, r * 0.28, r * 0.28);
        }
    } else if (kind == QStringLiteral("clip")) {
        const qreal fw = badgeRect.width() * 0.54;
        const qreal fh = badgeRect.height() * 0.46;
        const QRectF frame(c.x() - fw * 0.5, c.y() - fh * 0.5, fw, fh);
        p.setPen(strokePen);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(frame, 2.2 * scale, 2.2 * scale);

        const qreal tri = 2.8 * scale;
        QPolygonF play;
        play << QPointF(c.x() - tri * 0.45, c.y() - tri * 0.8)
             << QPointF(c.x() - tri * 0.45, c.y() + tri * 0.8)
             << QPointF(c.x() + tri * 0.85, c.y());
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawPolygon(play);
    } else if (kind == QStringLiteral("screenshot")) {
        const qreal b = badgeRect.width() * 0.27;
        const qreal arm = 3.2 * scale;
        p.setPen(strokePen);
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(QPolygonF{
            QPointF(c.x() - b, c.y() - b + arm),
            QPointF(c.x() - b, c.y() - b),
            QPointF(c.x() - b + arm, c.y() - b)});
        p.drawPolyline(QPolygonF{
            QPointF(c.x() + b - arm, c.y() - b),
            QPointF(c.x() + b, c.y() - b),
            QPointF(c.x() + b, c.y() - b + arm)});
        p.drawPolyline(QPolygonF{
            QPointF(c.x() + b, c.y() + b - arm),
            QPointF(c.x() + b, c.y() + b),
            QPointF(c.x() + b - arm, c.y() + b)});
        p.drawPolyline(QPolygonF{
            QPointF(c.x() - b + arm, c.y() + b),
            QPointF(c.x() - b, c.y() + b),
            QPointF(c.x() - b, c.y() + b - arm)});

        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawEllipse(c, 2.3 * scale, 2.3 * scale);
    } else if (kind == QStringLiteral("record")) {
        p.setPen(QPen(ink, std::max(1.2, 1.45 * scale)));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, r * 0.92, r * 0.92);
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawEllipse(c, r * 0.48, r * 0.48);
    } else if (kind == QStringLiteral("bookmark")) {
        const qreal bw = badgeRect.width() * 0.34;
        const qreal bh = badgeRect.height() * 0.50;
        QPolygonF ribbon;
        ribbon << QPointF(c.x() - bw * 0.5, c.y() - bh * 0.5)
               << QPointF(c.x() + bw * 0.5, c.y() - bh * 0.5)
               << QPointF(c.x() + bw * 0.5, c.y() + bh * 0.5)
               << QPointF(c.x(), c.y() + bh * 0.16)
               << QPointF(c.x() - bw * 0.5, c.y() + bh * 0.5);
        p.setPen(strokePen);
        p.setBrush(QColor(ink.red(), ink.green(), ink.blue(), 60));
        p.drawPolygon(ribbon);
    } else if (kind == QStringLiteral("success")) {
        p.setPen(strokePen);
        p.drawPolyline(QPolygonF{
            QPointF(c.x() - 4.2 * scale, c.y() + 0.3 * scale),
            QPointF(c.x() - 1.1 * scale, c.y() + 3.4 * scale),
            QPointF(c.x() + 4.4 * scale, c.y() - 3.2 * scale)});
    } else if (kind == QStringLiteral("error")) {
        const qreal d = 3.6 * scale;
        p.setPen(strokePen);
        p.drawLine(QPointF(c.x() - d, c.y() - d), QPointF(c.x() + d, c.y() + d));
        p.drawLine(QPointF(c.x() + d, c.y() - d), QPointF(c.x() - d, c.y() + d));
    } else if (kind == QStringLiteral("warning")) {
        p.setPen(strokePen);
        p.drawLine(QPointF(c.x(), c.y() - 4.0 * scale), QPointF(c.x(), c.y() + 0.8 * scale));
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawEllipse(QPointF(c.x(), c.y() + 3.6 * scale), 1.1 * scale, 1.1 * scale);
    } else {
        p.setPen(strokePen);
        p.drawEllipse(c, r * 0.92, r * 0.92);
        p.drawLine(QPointF(c.x(), c.y() - 0.6 * scale), QPointF(c.x(), c.y() + 3.1 * scale));
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawEllipse(QPointF(c.x(), c.y() - 3.0 * scale), 1.0 * scale, 1.0 * scale);
    }

    p.restore();
}

constexpr qreal kCardHeight = 58.0;
constexpr qreal kCardRadius = 5.0;
constexpr qreal kTileSize = 36.0;
constexpr qreal kTileRadius = 4.0;
constexpr qreal kTileOutlineGap = 3.0;
constexpr qreal kTileTextGap = 14.0;
constexpr qreal kTrailingPad = 20.0;

QRectF tileRect(const QRectF& cardRect, qreal scale)
{
    const qreal side = kTileSize * scale;
    const qreal inset = (cardRect.height() - side) * 0.5;
    return QRectF(cardRect.left() + inset, cardRect.top() + inset, side, side);
}

qreal textLeftOffset(qreal cardH, qreal scale)
{
    return (cardH + kTileSize * scale) * 0.5 + kTileTextGap * scale;
}

void drawProgressBar(
    QPainter& p,
    const QRectF& cardRect,
    const QString& progressStyle,
    qreal progressFraction,
    const QColor& accent,
    qreal scale,
    qreal cardOpacity)
{
    const qreal clamped = std::clamp(progressFraction, 0.0, 1.0);
    if (clamped <= 0.0) {
        return;
    }

    p.save();
    p.setOpacity(cardOpacity);

    if (ConfigManager::normalizeOsdProgressStyle(progressStyle) == QStringLiteral("bar")) {
        const qreal radius = kCardRadius * scale;
        const qreal barH = std::max(2.0, 3.0 * scale);
        QPainterPath clipPath;
        clipPath.addRoundedRect(cardRect, radius, radius);
        p.setClipPath(clipPath);
        p.fillRect(QRectF(cardRect.left(), cardRect.bottom() - barH, cardRect.width() * clamped, barH), accent);
        p.restore();
        return;
    }

    // The remaining time runs along the outline of the tile, like the outline of a selected clip.
    const qreal gap = kTileOutlineGap * scale;
    const QRectF outline = tileRect(cardRect, scale).adjusted(-gap, -gap, gap, gap);
    const qreal radius = kTileRadius * scale + gap * 0.6;
    const qreal width = std::max(1.5, 2.0 * scale);
    QPainterPath path;
    path.moveTo(outline.center().x(), outline.top());
    path.lineTo(outline.right() - radius, outline.top());
    path.arcTo(outline.right() - 2 * radius, outline.top(), 2 * radius, 2 * radius, 90, -90);
    path.lineTo(outline.right(), outline.bottom() - radius);
    path.arcTo(outline.right() - 2 * radius, outline.bottom() - 2 * radius, 2 * radius, 2 * radius, 0, -90);
    path.lineTo(outline.left() + radius, outline.bottom());
    path.arcTo(outline.left(), outline.bottom() - 2 * radius, 2 * radius, 2 * radius, 270, -90);
    path.lineTo(outline.left(), outline.top() + radius);
    path.arcTo(outline.left(), outline.top(), 2 * radius, 2 * radius, 180, -90);
    path.closeSubpath();
    p.setBrush(Qt::NoBrush);
    QPen pen(accent, width, Qt::SolidLine, Qt::FlatCap);
    const qreal length = path.length() / width;
    pen.setDashPattern({std::max(0.01, length * clamped), length + 1.0});
    p.setPen(pen);
    p.drawPath(path);
    p.restore();
}

#ifdef _WIN32

constexpr wchar_t kOsdWindowClassName[] = L"ClipStudioNativeOsdWndClass";

LRESULT CALLBACK osdWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_ERASEBKGND:
        return 1;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

UINT queryMonitorDpi(HMONITOR monitor, HWND hwnd)
{
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (HMODULE shcore = GetModuleHandleW(L"shcore.dll")) {
        auto fn = reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(shcore, "GetDpiForMonitor"));
        if (fn && monitor) {
            UINT dpiX = 96;
            UINT dpiY = 96;
            if (SUCCEEDED(fn(monitor, 0, &dpiX, &dpiY)) && dpiX >= 72) {
                return dpiX;
            }
        }
    }

    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        auto fn = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(user32, "GetDpiForWindow"));
        if (fn && hwnd) {
            const UINT dpi = fn(hwnd);
            if (dpi >= 72) {
                return dpi;
            }
        }
    }

    if (HDC dc = GetDC(nullptr)) {
        const int logPx = GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(nullptr, dc);
        if (logPx >= 72) {
            return static_cast<UINT>(logPx);
        }
    }
    return 96;
}

bool isForegroundWindowFullscreen(HWND fg, const MONITORINFO& mi)
{
    if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) {
        return false;
    }

    wchar_t cls[64]{};
    GetClassNameW(fg, cls, 64);
    if (_wcsicmp(cls, L"Progman") == 0 ||
        _wcsicmp(cls, L"WorkerW") == 0 ||
        _wcsicmp(cls, L"Shell_TrayWnd") == 0) {
        return false;
    }

    RECT fgRect{};
    if (!GetWindowRect(fg, &fgRect)) {
        return false;
    }

    return fgRect.left <= mi.rcMonitor.left + 2 &&
           fgRect.top <= mi.rcMonitor.top + 2 &&
           fgRect.right >= mi.rcMonitor.right - 2 &&
           fgRect.bottom >= mi.rcMonitor.bottom - 2;
}

QImage captureDesktopBackdrop(int screenX, int screenY, int widthPx, int heightPx)
{
    if (widthPx < 2 || heightPx < 2) {
        return {};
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
    bmi.bmiHeader.biWidth = widthPx;
    bmi.bmiHeader.biHeight = -heightPx;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) {
            DeleteObject(dib);
        }
        DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);
        return {};
    }

    HGDIOBJ prev = SelectObject(memDc, dib);
    QImage snapshot;
    if (BitBlt(memDc, 0, 0, widthPx, heightPx, screenDc, screenX, screenY, SRCCOPY)) {
        snapshot = QImage(static_cast<const uchar*>(bits), widthPx, heightPx, widthPx * 4, QImage::Format_RGB32).copy();
    }

    SelectObject(memDc, prev);
    DeleteObject(dib);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    return snapshot;
}

#endif

struct CardLayout {
    QString titleText;
    QString detailText;
    bool hasDetail = false;
    QFont titleFont;
    QFont detailFont;
    int cardW = 200;
    int cardH = 40;
};

CardLayout measureCardLayout(const NativeOsdOverlay::ToastSpec& spec, qreal scale)
{
    CardLayout out;
    const QString rawFamily = spec.fontFamily.trimmed().isEmpty() ? QStringLiteral("Barlow") : spec.fontFamily.trimmed();
    out.titleText = spec.title.trimmed();
    out.detailText = spec.detail.trimmed();
    out.hasDetail = !out.detailText.isEmpty();

    const QStringList fallbacks{QStringLiteral("Segoe UI"), QStringLiteral("Sans Serif")};
    out.titleFont.setFamilies(QStringList{
        rawFamily == QStringLiteral("Barlow") ? QStringLiteral("Barlow Condensed") : rawFamily} + fallbacks);
    out.titleFont.setWeight(QFont::DemiBold);
    out.titleFont.setPixelSize(std::max(13, qRound((out.hasDetail ? 21.0 : 23.0) * scale)));
    out.detailFont.setFamilies(QStringList{rawFamily} + fallbacks);
    out.detailFont.setWeight(QFont::Medium);
    out.detailFont.setPixelSize(std::max(10, qRound(12.5 * scale)));

    const qreal cardH = kCardHeight * scale;
    const qreal textW = std::max(
        QFontMetricsF(out.titleFont).horizontalAdvance(out.titleText),
        out.hasDetail ? QFontMetricsF(out.detailFont).horizontalAdvance(out.detailText) : 0.0);
    const qreal fixedSpan = textLeftOffset(cardH, scale) + kTrailingPad * scale + 2.0;
    out.cardW = std::clamp(qCeil(fixedSpan + textW), qRound(180.0 * scale), qRound(380.0 * scale));
    out.cardH = qRound(cardH);
    return out;
}

void boxBlurInPlace(QImage& img, int radius, int passes)
{
    const int w = img.width();
    const int h = img.height();
    if (w < 2 || h < 2 || radius < 1) {
        return;
    }
    const int diameter = radius * 2 + 1;
    QImage tmp(w, h, QImage::Format_RGB32);

    for (int pass = 0; pass < passes; ++pass) {
        for (int y = 0; y < h; ++y) {
            const auto* srcRow = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            auto* dstRow = reinterpret_cast<QRgb*>(tmp.scanLine(y));
            int sumR = 0;
            int sumG = 0;
            int sumB = 0;
            for (int k = -radius; k <= radius; ++k) {
                const QRgb px = srcRow[std::clamp(k, 0, w - 1)];
                sumR += qRed(px);
                sumG += qGreen(px);
                sumB += qBlue(px);
            }
            for (int x = 0; x < w; ++x) {
                dstRow[x] = qRgb((sumR + radius) / diameter, (sumG + radius) / diameter, (sumB + radius) / diameter);
                const QRgb outPx = srcRow[std::clamp(x - radius, 0, w - 1)];
                const QRgb inPx = srcRow[std::clamp(x + radius + 1, 0, w - 1)];
                sumR += qRed(inPx) - qRed(outPx);
                sumG += qGreen(inPx) - qGreen(outPx);
                sumB += qBlue(inPx) - qBlue(outPx);
            }
        }

        for (int x = 0; x < w; ++x) {
            int sumR = 0;
            int sumG = 0;
            int sumB = 0;
            for (int k = -radius; k <= radius; ++k) {
                const QRgb px = reinterpret_cast<const QRgb*>(tmp.constScanLine(std::clamp(k, 0, h - 1)))[x];
                sumR += qRed(px);
                sumG += qGreen(px);
                sumB += qBlue(px);
            }
            for (int y = 0; y < h; ++y) {
                reinterpret_cast<QRgb*>(img.scanLine(y))[x] =
                    qRgb((sumR + radius) / diameter, (sumG + radius) / diameter, (sumB + radius) / diameter);
                const QRgb outPx = reinterpret_cast<const QRgb*>(tmp.constScanLine(std::clamp(y - radius, 0, h - 1)))[x];
                const QRgb inPx = reinterpret_cast<const QRgb*>(tmp.constScanLine(std::clamp(y + radius + 1, 0, h - 1)))[x];
                sumR += qRed(inPx) - qRed(outPx);
                sumG += qGreen(inPx) - qGreen(outPx);
                sumB += qBlue(inPx) - qBlue(outPx);
            }
        }
    }
}

void boostSaturationInPlace(QImage& img, qreal amount)
{
    for (int y = 0; y < img.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = row[x];
            const qreal r = qRed(px);
            const qreal g = qGreen(px);
            const qreal b = qBlue(px);
            const qreal luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            auto ch = [&](qreal c) { return std::clamp(qRound(luma + (c - luma) * amount), 0, 255); };
            row[x] = qRgb(ch(r), ch(g), ch(b));
        }
    }
}

void paintShadow(QPainter& p, const QRectF& cardRect, qreal radius, qreal scale)
{
    constexpr int kAlphas[] = {40, 24, 12, 5};
    p.save();
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 4; ++i) {
        const qreal e = (i + 1) * 1.5 * scale;
        const qreal dy = 1.6 * scale;
        p.setBrush(QColor(0, 0, 0, kAlphas[i]));
        p.drawRoundedRect(
            cardRect.adjusted(-e * 0.5, -e * 0.2 + dy, e * 0.5, e * 0.9 + dy),
            radius + e * 0.45,
            radius + e * 0.45);
    }
    p.restore();
}

bool paintCardSurface(
    QPainter& p,
    const QRectF& cardRect,
    qreal radius,
    qreal scale,
    bool glassEffect,
    const QImage& backdropImage,
    const QString& compositorBlurLevel = QString())
{
    const bool hasBackdrop = !backdropImage.isNull();
    const bool hasCompositorBlur = (compositorBlurLevel == QStringLiteral("light") ||
                                    compositorBlurLevel == QStringLiteral("strong"));
    const bool lightCompositorBlur = (compositorBlurLevel == QStringLiteral("light"));
    const bool hasBlur = hasBackdrop || hasCompositorBlur;
    paintShadow(p, cardRect, radius, scale);

    QPainterPath clipPath;
    clipPath.addRoundedRect(cardRect, radius, radius);
    p.save();
    p.setClipPath(clipPath);

    if (hasBackdrop) {
        p.drawImage(cardRect, backdropImage);
    }

    int alphaTop = 245;
    int alphaBot = 245;
    if (hasBlur && glassEffect) {
        alphaTop = (hasCompositorBlur && lightCompositorBlur) ? 140 : 120;
        alphaBot = (hasCompositorBlur && lightCompositorBlur) ? 168 : 150;
    } else if (hasBlur) {
        alphaTop = (hasCompositorBlur && lightCompositorBlur) ? 196 : 178;
        alphaBot = (hasCompositorBlur && lightCompositorBlur) ? 214 : 200;
    } else if (glassEffect) {
        alphaTop = 165;
        alphaBot = 190;
    }
    QLinearGradient tint(cardRect.topLeft(), cardRect.bottomLeft());
    tint.setColorAt(0.0, QColor(12, 12, 14, alphaTop));
    tint.setColorAt(1.0, QColor(7, 7, 8, alphaBot));
    p.fillRect(cardRect, tint);

    if (glassEffect) {
        QLinearGradient sheen(
            cardRect.topLeft(),
            QPointF(cardRect.left() + cardRect.width() * 0.42, cardRect.bottom() + cardRect.height() * 0.4));
        sheen.setColorAt(0.0, QColor(255, 255, 255, 58));
        sheen.setColorAt(0.45, QColor(255, 255, 255, 14));
        sheen.setColorAt(0.70, QColor(255, 255, 255, 0));
        p.fillRect(cardRect, sheen);

        QLinearGradient glow(cardRect.bottomLeft(), QPointF(cardRect.left(), cardRect.bottom() - cardRect.height() * 0.45));
        glow.setColorAt(0.0, QColor(255, 255, 255, 18));
        glow.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.fillRect(cardRect, glow);

        const qreal hiInset = std::min(radius * 0.8, cardRect.width() * 0.2);
        QLinearGradient hiGrad(cardRect.left() + hiInset, 0, cardRect.right() - hiInset, 0);
        hiGrad.setColorAt(0.0, QColor(255, 255, 255, 0));
        hiGrad.setColorAt(0.3, QColor(255, 255, 255, 110));
        hiGrad.setColorAt(0.7, QColor(255, 255, 255, 110));
        hiGrad.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.setPen(QPen(QBrush(hiGrad), 1.0));
        p.drawLine(
            QPointF(cardRect.left() + hiInset, cardRect.top() + 1.0),
            QPointF(cardRect.right() - hiInset, cardRect.top() + 1.0));
    }
    p.restore();

    const QRectF rimRect = cardRect.adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal rimRad = std::max(0.0, radius - 0.5);
    p.setBrush(Qt::NoBrush);
    if (glassEffect) {
        QLinearGradient rimGrad(cardRect.topLeft(), cardRect.bottomLeft());
        rimGrad.setColorAt(0.0, QColor(255, 255, 255, 105));
        rimGrad.setColorAt(1.0, QColor(255, 255, 255, 26));
        p.setPen(QPen(QBrush(rimGrad), 1.0));
    } else {
        p.setPen(QPen(QColor(255, 255, 255, hasBlur ? 40 : 22), 1.0));
    }
    p.drawRoundedRect(rimRect, rimRad, rimRad);
    return glassEffect || hasBlur;
}

void drawTextLine(QPainter& p, const QRectF& rect, const QString& text, const QColor& color, bool translucent)
{
    const int flags = Qt::AlignLeft | Qt::AlignVCenter;
    if (translucent) {
        p.setPen(QColor(0, 0, 0, 120));
        p.drawText(rect.translated(0.0, 1.0), flags, text);
    }
    p.setPen(color);
    p.drawText(rect, flags, text);
}

}

NativeOsdOverlay::NativeOsdOverlay(QObject* parent)
    : QObject(parent)
    , m_animTimer(new QTimer(this))
{
    m_animTimer->setTimerType(Qt::PreciseTimer);
    connect(m_animTimer, &QTimer::timeout, this, &NativeOsdOverlay::onAnimTick);

#ifdef _WIN32
    if (QGuiApplication::platformName().compare(QStringLiteral("windows"), Qt::CaseInsensitive) == 0) {
        m_supported = ensureNativeWindow();
    }
#elif defined(__linux__)
    m_linuxOsd = std::make_unique<LinuxOsdOverlay>(this);
    m_supported = m_linuxOsd->isSupported();
#endif
}

NativeOsdOverlay::~NativeOsdOverlay()
{
    if (m_animTimer) {
        m_animTimer->stop();
    }
#ifdef _WIN32
    releaseDibSurface();
    destroyNativeWindow();
#elif defined(__linux__)
    m_linuxOsd.reset();
#endif
}

bool NativeOsdOverlay::isSupported() const
{
#ifdef __linux__
    return m_linuxOsd ? m_linuxOsd->isSupported() : false;
#else
    return m_supported;
#endif
}

bool NativeOsdOverlay::isVisible() const
{
#ifdef __linux__
    return m_linuxOsd ? m_linuxOsd->isVisible() : false;
#else
    return m_phase != AnimPhase::Hidden;
#endif
}

qreal NativeOsdOverlay::scaleForPreset(const QString& sizePreset)
{
    const QString norm = sizePreset.trimmed().toLower();
    if (norm == QStringLiteral("small")) {
        return 0.85;
    }
    if (norm == QStringLiteral("large")) {
        return 1.18;
    }
    return 1.0;
}

QImage NativeOsdOverlay::processBackdrop(
    const QImage& raw,
    const QRect& cardRectInRaw,
    const QString& blurLevel,
    qreal scale)
{
    const QString level = ConfigManager::normalizeOsdBlur(blurLevel);
    if (level == QStringLiteral("off") || raw.isNull() || raw.width() < 4 || raw.height() < 4) {
        return {};
    }

    const bool strong = (level == QStringLiteral("strong"));
    const int downscale = strong ? 3 : 2;
    const int radius = std::max(strong ? 3 : 2, qRound((strong ? 4.0 : 2.5) * scale));
    const int passes = strong ? 3 : 2;

    const int dsW = std::max(2, raw.width() / downscale);
    const int dsH = std::max(2, raw.height() / downscale);
    QImage reduced = raw.convertToFormat(QImage::Format_RGB32)
                       .scaled(dsW, dsH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    boxBlurInPlace(reduced, radius, passes);
    boostSaturationInPlace(reduced, strong ? 1.45 : 1.3);

    const qreal fx = static_cast<qreal>(dsW) / raw.width();
    const qreal fy = static_cast<qreal>(dsH) / raw.height();
    QRect crop(
        qFloor(cardRectInRaw.x() * fx),
        qFloor(cardRectInRaw.y() * fy),
        std::max(1, qCeil(cardRectInRaw.width() * fx)),
        std::max(1, qCeil(cardRectInRaw.height() * fy)));
    crop = crop.intersected(reduced.rect());
    if (crop.isEmpty()) {
        return reduced;
    }
    return reduced.copy(crop);
}

QImage NativeOsdOverlay::renderCardImage(
    const ToastSpec& spec,
    qreal progressFraction,
    qreal dpr,
    QSize* logicalCardSizeOut,
    const QImage& backdropImage)
{
    const qreal s = scaleForPreset(spec.sizePreset);
    const qreal op = std::clamp(spec.opacityPercent, 40, 100) / 100.0;
    const qreal clampedDpr = std::clamp(dpr, 1.0, 3.0);
    const CardLayout layout = measureCardLayout(spec, s);
    const QFontMetricsF titleFm(layout.titleFont);
    const QFontMetricsF detailFm(layout.detailFont);
    const KindColors colors = colorsForKind(spec.kind);
    const int pad = qRound(10.0 * s);

    if (logicalCardSizeOut) {
        *logicalCardSizeOut = QSize(layout.cardW, layout.cardH);
    }

    const int imgW = std::max(1, qRound((layout.cardW + 2 * pad) * clampedDpr));
    const int imgH = std::max(1, qRound((layout.cardH + 2 * pad) * clampedDpr));
    QImage img(imgW, imgH, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform, true);
    p.scale(clampedDpr, clampedDpr);
    p.setOpacity(op);

    const QRectF cardRect(pad, pad, layout.cardW, layout.cardH);
    const qreal radius = kCardRadius * s;
#ifdef __linux__
    const QString compositorBlur = backdropImage.isNull()
        ? ConfigManager::normalizeOsdBlur(spec.blurLevel)
        : QStringLiteral("off");
#else
    const QString compositorBlur;
#endif
    const bool translucent = paintCardSurface(p, cardRect, radius, s, spec.glassEffect, backdropImage, compositorBlur);

    const QRectF tile = tileRect(cardRect, s);
    p.setPen(Qt::NoPen);
    p.setBrush(colors.tile);
    p.drawRoundedRect(tile, kTileRadius * s, kTileRadius * s);
    drawSemanticGlyph(p, tile, spec.kind, colors.ink, s * 1.2);

    const QColor detailColor = translucent ? QColor(224, 224, 228) : QColor(180, 180, 184);
    const qreal textLeft = cardRect.left() + textLeftOffset(cardRect.height(), s);
    const qreal textW = std::max(24.0, cardRect.right() - kTrailingPad * s - textLeft);
    const qreal titleH = titleFm.height();
    const qreal detailH = layout.hasDetail ? detailFm.height() : 0.0;
    const qreal overlap = layout.hasDetail ? 1.5 * s : 0.0;
    const qreal top = cardRect.center().y() - (titleH + detailH - overlap) * 0.5;

    p.setFont(layout.titleFont);
    drawTextLine(p, QRectF(textLeft, top, textW, titleH),
                 titleFm.elidedText(layout.titleText, Qt::ElideRight, textW), QColor(255, 255, 255), translucent);
    if (layout.hasDetail) {
        p.setFont(layout.detailFont);
        drawTextLine(p, QRectF(textLeft, top + titleH - overlap, textW, detailH),
                     detailFm.elidedText(layout.detailText, Qt::ElideRight, textW), detailColor, translucent);
    }
    p.end();

    if (progressFraction > 0.0) {
        QPainter progPainter(&img);
        progPainter.setRenderHint(QPainter::Antialiasing, true);
        progPainter.scale(clampedDpr, clampedDpr);
        drawProgressBar(progPainter, cardRect, spec.progressStyle, progressFraction,
                        progressColorForKind(spec.kind),
                        s, op);
        progPainter.end();
    }
    return img;
}

void NativeOsdOverlay::showToast(const ToastSpec& spec)
{
    m_activeSpec = spec;
    m_activeSpec.durationMs = std::clamp(spec.durationMs, 800, 10000);
    m_activeSpec.opacityPercent = std::clamp(spec.opacityPercent, 40, 100);

#ifndef _WIN32
#ifdef __linux__
    if (m_linuxOsd) {
        m_linuxOsd->showToast(m_activeSpec);
    }
#else
    Q_UNUSED(spec);
#endif
    return;
#else
    if (!m_supported && !ensureNativeWindow()) {
        return;
    }

    const bool wasVisible = (m_phase != AnimPhase::Hidden);
    updateMonitorPlacement();
    m_lastProgressPx = -1;
    m_needsTopmostRaise = true;

    if (m_baseCardImage.isNull() || !ensureDibSurface(m_baseCardImage.width(), m_baseCardImage.height())) {
        return;
    }

    m_phase = AnimPhase::Entering;
    m_phaseClock.restart();

    const qreal s = scaleForPreset(m_activeSpec.sizePreset);
    const int slideMax = qRound((wasVisible ? 10.0 : 24.0) * s * m_dpr);
    const int initialSlide = m_isLeft ? -slideMax : slideMax;
    renderPhaseFrame(1.0, wasVisible ? 0.5 : 0.0, initialSlide);
    m_animTimer->start(kAnimTickMs);
#endif
}

void NativeOsdOverlay::dismiss(bool immediate)
{
#ifndef _WIN32
#ifdef __linux__
    if (m_linuxOsd) {
        m_linuxOsd->dismiss(immediate);
    }
#else
    Q_UNUSED(immediate);
#endif
    m_phase = AnimPhase::Hidden;
    if (m_animTimer) {
        m_animTimer->stop();
    }
#else
    if (m_phase == AnimPhase::Hidden) {
        return;
    }
    if (immediate) {
        if (m_animTimer) {
            m_animTimer->stop();
        }
        m_phase = AnimPhase::Hidden;
        if (m_hwnd && m_windowShown) {
            ShowWindow(static_cast<HWND>(m_hwnd), SW_HIDE);
            m_windowShown = false;
        }
        releaseDibSurface();
        m_baseCardImage = QImage();
        return;
    }
    if (m_phase != AnimPhase::Exiting) {
        m_phase = AnimPhase::Exiting;
        m_phaseClock.restart();
        m_animTimer->start(kAnimTickMs);
    }
#endif
}

void NativeOsdOverlay::onAnimTick()
{
#ifndef _WIN32
    if (m_animTimer) {
        m_animTimer->stop();
    }
    m_phase = AnimPhase::Hidden;
#else
    const qint64 elapsedMs = m_phaseClock.elapsed();
    const qreal s = scaleForPreset(m_activeSpec.sizePreset);

    if (m_phase == AnimPhase::Entering) {
        const int dur = m_windowShown ? kReplaceDurationMs : kEnterDurationMs;
        const qreal t = std::clamp(static_cast<qreal>(elapsedMs) / static_cast<qreal>(dur), 0.0, 1.0);
        const qreal eased = easeOutCubic(t);
        const qreal slideMag = (1.0 - eased) * 24.0 * s * m_dpr;
        const int slidePx = qRound(m_isLeft ? -slideMag : slideMag);
        renderPhaseFrame(1.0, eased, slidePx);
        if (t >= 1.0) {
            m_phase = AnimPhase::Holding;
            m_phaseClock.restart();
            m_animTimer->start(kHoldTickMs);
        }
        return;
    }

    if (m_phase == AnimPhase::Holding) {
        const qreal frac = 1.0 - std::clamp(static_cast<qreal>(elapsedMs) / static_cast<qreal>(m_activeSpec.durationMs), 0.0, 1.0);
        const int progressPx = qRound(frac * m_logicalCardSize.width() * m_dpr);
        if (progressPx != m_lastProgressPx) {
            m_lastProgressPx = progressPx;
            renderPhaseFrame(frac, 1.0, 0);
        }
        if (elapsedMs >= m_activeSpec.durationMs) {
            m_phase = AnimPhase::Exiting;
            m_phaseClock.restart();
            m_animTimer->start(kAnimTickMs);
        }
        return;
    }

    if (m_phase == AnimPhase::Exiting) {
        const qreal t = std::clamp(static_cast<qreal>(elapsedMs) / static_cast<qreal>(kExitDurationMs), 0.0, 1.0);
        const qreal eased = easeInCubic(t);
        const qreal slideMag = eased * 14.0 * s * m_dpr;
        const int slidePx = qRound(m_isLeft ? -slideMag : slideMag);
        const qreal alpha = 1.0 - eased;
        if (t >= 1.0) {
            dismiss(true);
            return;
        }
        renderPhaseFrame(0.0, alpha, slidePx);
    }
#endif
}

#ifdef _WIN32

bool NativeOsdOverlay::ensureNativeWindow()
{
    if (m_hwnd) {
        return true;
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    if (!GetClassInfoExW(hInst, kOsdWindowClassName, &wc)) {
        wc.lpfnWndProc = osdWindowProc;
        wc.hInstance = hInst;
        wc.lpszClassName = kOsdWindowClassName;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
    }

    const DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    HWND hwnd = CreateWindowExW(
        exStyle,
        kOsdWindowClassName,
        L"ClipStudioOsd",
        WS_POPUP,
        0, 0, 1, 1,
        nullptr,
        nullptr,
        hInst,
        nullptr);
    if (!hwnd) {
        return false;
    }

    m_hwnd = hwnd;
    m_supported = true;
    return true;
}

void NativeOsdOverlay::destroyNativeWindow()
{
    if (m_hwnd) {
        DestroyWindow(static_cast<HWND>(m_hwnd));
        m_hwnd = nullptr;
    }
    m_windowShown = false;
    m_supported = false;
}

bool NativeOsdOverlay::ensureDibSurface(int pixelWidth, int pixelHeight)
{
    if (pixelWidth <= 0 || pixelHeight <= 0) {
        return false;
    }
    if (m_dibBitmap && m_dibBits && m_dibWidth == pixelWidth && m_dibHeight == pixelHeight) {
        return true;
    }

    releaseDibSurface();

    HDC screenDc = GetDC(nullptr);
    if (!screenDc) {
        return false;
    }
    HDC memDc = CreateCompatibleDC(screenDc);
    if (!memDc) {
        ReleaseDC(nullptr, screenDc);
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = pixelWidth;
    bmi.bmiHeader.biHeight = -pixelHeight;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);

    if (!dib || !bits) {
        if (dib) {
            DeleteObject(dib);
        }
        DeleteDC(memDc);
        return false;
    }

    m_memDc = memDc;
    m_dibBitmap = dib;
    m_prevBitmap = SelectObject(memDc, dib);
    m_dibBits = bits;
    m_dibWidth = pixelWidth;
    m_dibHeight = pixelHeight;
    return true;
}

void NativeOsdOverlay::releaseDibSurface()
{
    if (m_memDc) {
        HDC memDc = static_cast<HDC>(m_memDc);
        if (m_prevBitmap) {
            SelectObject(memDc, static_cast<HGDIOBJ>(m_prevBitmap));
            m_prevBitmap = nullptr;
        }
        if (m_dibBitmap) {
            DeleteObject(static_cast<HGDIOBJ>(m_dibBitmap));
            m_dibBitmap = nullptr;
        }
        DeleteDC(memDc);
        m_memDc = nullptr;
    } else if (m_dibBitmap) {
        DeleteObject(static_cast<HGDIOBJ>(m_dibBitmap));
        m_dibBitmap = nullptr;
    }
    m_dibBits = nullptr;
    m_dibWidth = 0;
    m_dibHeight = 0;
}

void NativeOsdOverlay::updateMonitorPlacement()
{
    HWND fg = GetForegroundWindow();
    HMONITOR monitor = fg
        ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
        : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi)) {
        mi.rcMonitor = RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        mi.rcWork = mi.rcMonitor;
    }

    const UINT dpi = queryMonitorDpi(monitor, static_cast<HWND>(m_hwnd));
    m_dpr = std::clamp(static_cast<qreal>(dpi) / 96.0, 1.0, 3.0);

    const RECT bounds = isForegroundWindowFullscreen(fg, mi) ? mi.rcMonitor : mi.rcWork;

    const qreal s = scaleForPreset(m_activeSpec.sizePreset);
    m_logicalPad = qRound(10.0 * s);
    const CardLayout layout = measureCardLayout(m_activeSpec, s);
    m_logicalCardSize = QSize(layout.cardW, layout.cardH);

    const int padPx = qRound(m_logicalPad * m_dpr);
    const int cardWpx = qRound(m_logicalCardSize.width() * m_dpr);
    const int cardHpx = qRound(m_logicalCardSize.height() * m_dpr);
    const int marginPx = qRound(kCornerMarginLogical * m_dpr);

    const QString pos = m_activeSpec.position.trimmed().toLower();
    m_isLeft = (pos == QStringLiteral("top_left") || pos == QStringLiteral("bottom_left"));
    const bool isBottom = (pos == QStringLiteral("bottom_left") || pos == QStringLiteral("bottom_right"));

    m_anchorX = m_isLeft
        ? (bounds.left + marginPx - padPx)
        : (bounds.right - marginPx - cardWpx - padPx);
    m_anchorY = isBottom
        ? (bounds.bottom - marginPx - cardHpx - padPx)
        : (bounds.top + marginPx - padPx);

    QImage blurredBackdrop;
    const QString blurLevel = ConfigManager::normalizeOsdBlur(m_activeSpec.blurLevel);
    if (blurLevel != QStringLiteral("off")) {
        if (m_hwnd && m_windowShown) {
            ShowWindow(static_cast<HWND>(m_hwnd), SW_HIDE);
            m_windowShown = false;
            DwmFlush();
        }
        const int extraPx = qRound((blurLevel == QStringLiteral("strong") ? 20.0 : 8.0) * s * m_dpr);
        const QRect cardPx(m_anchorX + padPx, m_anchorY + padPx, cardWpx, cardHpx);
        const QRect monitorPx(
            mi.rcMonitor.left,
            mi.rcMonitor.top,
            mi.rcMonitor.right - mi.rcMonitor.left,
            mi.rcMonitor.bottom - mi.rcMonitor.top);
        const QRect capturePx = cardPx.adjusted(-extraPx, -extraPx, extraPx, extraPx).intersected(monitorPx);
        if (!capturePx.isEmpty()) {
            const QImage rawBackdrop = captureDesktopBackdrop(capturePx.x(), capturePx.y(), capturePx.width(), capturePx.height());
            blurredBackdrop = processBackdrop(rawBackdrop, cardPx.translated(-capturePx.topLeft()), blurLevel, s * m_dpr);
        }
    }

    m_baseCardImage = renderCardImage(m_activeSpec, 0.0, m_dpr, &m_logicalCardSize, blurredBackdrop);
}

void NativeOsdOverlay::renderPhaseFrame(qreal progressFraction, qreal animAlpha, int slidePx)
{
    if (!m_hwnd || !m_memDc || !m_dibBits || m_baseCardImage.isNull()) {
        return;
    }

    const int w = m_baseCardImage.width();
    const int h = m_baseCardImage.height();
    if (w != m_dibWidth || h != m_dibHeight) {
        return;
    }

    const qsizetype byteCount = static_cast<qsizetype>(w) * static_cast<qsizetype>(h) * 4;
    if (m_baseCardImage.bytesPerLine() == w * 4) {
        std::memcpy(m_dibBits, m_baseCardImage.constBits(), static_cast<size_t>(byteCount));
    } else {
        auto* dst = static_cast<uchar*>(m_dibBits);
        for (int y = 0; y < h; ++y) {
            std::memcpy(dst + static_cast<qsizetype>(y) * w * 4, m_baseCardImage.constScanLine(y), static_cast<size_t>(w) * 4);
        }
    }

    if (progressFraction > 0.0) {
        QImage dibView(static_cast<uchar*>(m_dibBits), w, h, w * 4, QImage::Format_ARGB32_Premultiplied);
        QPainter p(&dibView);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.scale(m_dpr, m_dpr);
        const qreal s = scaleForPreset(m_activeSpec.sizePreset);
        const qreal op = std::clamp(m_activeSpec.opacityPercent, 40, 100) / 100.0;
        const QRectF cardRect(m_logicalPad, m_logicalPad, m_logicalCardSize.width(), m_logicalCardSize.height());
        drawProgressBar(p, cardRect, m_activeSpec.progressStyle, progressFraction, progressColorForKind(m_activeSpec.kind), s, op);
        p.end();
    }

    HWND hwnd = static_cast<HWND>(m_hwnd);
    if (!m_windowShown || m_needsTopmostRaise) {
        SetWindowPos(
            hwnd,
            HWND_TOPMOST,
            m_anchorX + slidePx,
            m_anchorY,
            w,
            h,
            SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOSENDCHANGING);
        m_windowShown = true;
        m_needsTopmostRaise = false;
    }

    POINT dstPos{m_anchorX + slidePx, m_anchorY};
    SIZE wndSize{w, h};
    POINT srcPos{0, 0};
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = static_cast<BYTE>(std::clamp(qRound(255.0 * std::clamp(animAlpha, 0.0, 1.0)), 0, 255));
    blend.AlphaFormat = AC_SRC_ALPHA;

    HDC screenDc = GetDC(nullptr);
    UpdateLayeredWindow(
        hwnd,
        screenDc,
        &dstPos,
        &wndSize,
        static_cast<HDC>(m_memDc),
        &srcPos,
        0,
        &blend,
        ULW_ALPHA);
    if (screenDc) {
        ReleaseDC(nullptr, screenDc);
    }
}

#endif

}
