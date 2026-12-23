#include "core/LinuxOsdOverlay.h"

#include "core/ConfigManager.h"

#include <QCursor>
#include <QGuiApplication>
#include <QMargins>
#include <QPainter>
#include <QRasterWindow>
#include <QRect>
#include <QRectF>
#include <QScreen>
#include <QSurfaceFormat>
#include <QTimer>
#include <QtMath>

#include <algorithm>
#include <cmath>

#if defined(CLIPSTUDIO_HAS_LAYERSHELLQT)
#include <LayerShellQt/Window>
#endif

#if defined(CLIPSTUDIO_HAS_KWINDOWSYSTEM)
#include <KWindowEffects>
#endif

namespace clipstudio {

namespace {

constexpr int kEnterDurationMs = 190;
constexpr int kReplaceDurationMs = 110;
constexpr int kExitDurationMs = 180;
constexpr int kAnimTickMs = 16;
constexpr int kHoldTickMs = 40;
constexpr qreal kCornerMarginLogical = 20.0;
constexpr qreal kEnterSlideLogical = 24.0;
constexpr qreal kReplaceSlideLogical = 10.0;
constexpr qreal kExitSlideLogical = 14.0;
constexpr qreal kBlurVisibilityAlphaThreshold = 0.25;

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

QRegion buildPillRegion(const QRectF& cardRect)
{
    const QRect r = cardRect.toRect().adjusted(1, 1, -1, -1);
    if (r.isEmpty() || r.height() <= 0) {
        return {};
    }
    if (r.width() <= r.height()) {
        return QRegion(r, QRegion::Ellipse);
    }

    const int d = r.height();
    const int half = d / 2;
    QRegion region;
    region |= QRegion(QRect(r.left(), r.top(), d, d), QRegion::Ellipse);
    region |= QRegion(QRect(r.left() + r.width() - d, r.top(), d, d), QRegion::Ellipse);
    region |= QRegion(QRect(r.left() + half, r.top(), r.width() - d, d), QRegion::Rectangle);
    return region;
}

}

class OsdRasterWindow final : public QRasterWindow {
public:
    explicit OsdRasterWindow(bool isX11Fallback)
    {
        QSurfaceFormat fmt;
        fmt.setAlphaBufferSize(8);
        setFormat(fmt);

        Qt::WindowFlags windowFlags =
            Qt::FramelessWindowHint |
            Qt::WindowTransparentForInput |
            Qt::WindowDoesNotAcceptFocus;
        if (isX11Fallback) {
            windowFlags |= Qt::Tool | Qt::WindowStaysOnTopHint;
        }
        setFlags(windowFlags);
        setTitle(QStringLiteral("ClipStudio OSD"));
        setObjectName(QStringLiteral("clipstudioNativeOsd"));
    }

    void setFrame(const QImage& image, qreal drawX, qreal alpha)
    {
        m_image = image;
        m_drawX = drawX;
        m_alpha = std::clamp(alpha, 0.0, 1.0);
        if (isVisible()) {
            update();
        }
    }

    void clearFrame()
    {
        m_image = QImage();
        m_alpha = 0.0;
    }

    qreal drawX() const { return m_drawX; }
    qreal alpha() const { return m_alpha; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(QRect(0, 0, width(), height()), Qt::transparent);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);

        if (!m_image.isNull() && m_alpha > 0.001) {
            p.setOpacity(m_alpha);
            p.drawImage(QPointF(m_drawX, 0.0), m_image);
        }
    }

    void exposeEvent(QExposeEvent* event) override
    {
        QRasterWindow::exposeEvent(event);
        if (isExposed()) {
            update();
        }
    }

private:
    QImage m_image;
    qreal m_drawX = 0.0;
    qreal m_alpha = 0.0;
};

LinuxOsdOverlay::LinuxOsdOverlay(QObject* parent)
    : QObject(parent)
    , m_animTimer(new QTimer(this))
{
    m_animTimer->setTimerType(Qt::PreciseTimer);
    connect(m_animTimer, &QTimer::timeout, this, &LinuxOsdOverlay::onAnimTick);

    const QString platform = QGuiApplication::platformName().trimmed().toLower();
    if (platform.startsWith(QStringLiteral("wayland"))) {
#if defined(CLIPSTUDIO_HAS_LAYERSHELLQT)
        m_useLayerShell = true;
        m_supported = true;
#else
        m_supported = false;
#endif
    } else if (platform == QStringLiteral("xcb")) {
        m_isX11 = true;
        m_supported = true;
    } else {
        m_supported = false;
    }
}

LinuxOsdOverlay::~LinuxOsdOverlay()
{
    if (m_animTimer) {
        m_animTimer->stop();
    }
    destroyWindow();
}

bool LinuxOsdOverlay::isSupported() const
{
    return m_supported;
}

bool LinuxOsdOverlay::isVisible() const
{
    return m_phase != AnimPhase::Hidden;
}

bool LinuxOsdOverlay::isCompositorBlurAvailable() const
{
#if defined(CLIPSTUDIO_HAS_KWINDOWSYSTEM)
    return KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind);
#else
    return false;
#endif
}

qreal LinuxOsdOverlay::currentDpr() const
{
    if (m_window && m_window->screen()) {
        return std::clamp(m_window->devicePixelRatio(), 1.0, 3.0);
    }
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        return std::clamp(screen->devicePixelRatio(), 1.0, 3.0);
    }
    return 1.0;
}

void LinuxOsdOverlay::ensureWindow()
{
    if (m_window) {
        return;
    }
    m_window = std::make_unique<OsdRasterWindow>(m_isX11);
    m_blurInitialized = false;
    m_lastBlurEnabled = false;
    m_lastBlurRegion = {};

    connect(m_window.get(), &QWindow::screenChanged, this, [this](QScreen*) {
        if (m_phase == AnimPhase::Hidden || !m_window) {
            return;
        }
        const qreal newDpr = currentDpr();
        if (qAbs(newDpr - m_dpr) > 0.01) {
            m_dpr = newDpr;
            const qreal progress = (m_phase == AnimPhase::Entering)
                ? 1.0
                : (m_phase == AnimPhase::Exiting ? 0.0 : -1.0);
            if (progress >= 0.0) {
                renderCardForProgress(progress);
            } else {
                const qint64 elapsedMs = m_phaseClock.elapsed();
                const qreal frac = 1.0 - std::clamp(
                    static_cast<qreal>(elapsedMs) / static_cast<qreal>(m_activeSpec.durationMs),
                    0.0,
                    1.0);
                renderCardForProgress(frac);
            }
            m_window->setFrame(m_cachedCardImage, m_window->drawX(), m_window->alpha());
        }
    });
}

void LinuxOsdOverlay::destroyWindow()
{
    if (m_window) {
#if defined(CLIPSTUDIO_HAS_KWINDOWSYSTEM)
        if (m_lastBlurEnabled) {
            KWindowEffects::enableBlurBehind(m_window.get(), false);
        }
#endif
        m_window->clearFrame();
        m_window->hide();
        m_window.reset();
    }
    m_blurInitialized = false;
    m_lastBlurEnabled = false;
    m_lastBlurRegion = {};
    m_cachedCardImage = QImage();
}

void LinuxOsdOverlay::configureWindowPlacement(const QSize& winSize)
{
    if (!m_window) {
        return;
    }

    const int vertMargin = std::max(0, m_marginLogical - m_logicalPad);

#if defined(CLIPSTUDIO_HAS_LAYERSHELLQT)
    if (m_useLayerShell) {
        if (auto* layerWin = LayerShellQt::Window::get(m_window.get())) {
            layerWin->setLayer(LayerShellQt::Window::LayerOverlay);
            layerWin->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
            layerWin->setExclusiveZone(-1);
            layerWin->setScope(QStringLiteral("notification"));
            [&winSize](auto* win) {
                if constexpr (requires { win->setActivateOnShow(false); }) {
                    win->setActivateOnShow(false);
                }
                if constexpr (requires { win->setWantsToBeOnActiveScreen(true); }) {
                    win->setWantsToBeOnActiveScreen(true);
                }
                if constexpr (requires { win->setDesiredSize(winSize); }) {
                    win->setDesiredSize(winSize);
                }
            }(layerWin);
            layerWin->setCloseOnDismissed(false);

            LayerShellQt::Window::Anchors anchors = LayerShellQt::Window::AnchorNone;
            anchors |= m_isLeft ? LayerShellQt::Window::AnchorLeft : LayerShellQt::Window::AnchorRight;
            anchors |= m_isBottom ? LayerShellQt::Window::AnchorBottom : LayerShellQt::Window::AnchorTop;
            layerWin->setAnchors(anchors);
            layerWin->setMargins(QMargins(
                0,
                m_isBottom ? 0 : vertMargin,
                0,
                m_isBottom ? vertMargin : 0));
        }
        m_window->resize(winSize);
        return;
    }
#endif

    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    QRect bounds = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
    if (bounds.isEmpty() && screen) {
        bounds = screen->geometry();
    }
    if (screen) {
        m_window->setScreen(screen);
    }

    const int winX = m_isLeft
        ? bounds.left()
        : (bounds.right() + 1 - winSize.width());
    const int winY = m_isBottom
        ? (bounds.bottom() + 1 - winSize.height() - vertMargin)
        : (bounds.top() + vertMargin);
    m_window->setGeometry(winX, winY, winSize.width(), winSize.height());
}

void LinuxOsdOverlay::renderCardForProgress(qreal progressFraction)
{
    m_cachedCardImage = NativeOsdOverlay::renderCardImage(
        m_renderSpec,
        progressFraction,
        m_dpr,
        &m_logicalCardSize,
        QImage());
    m_cachedCardImage.setDevicePixelRatio(m_dpr);
}

void LinuxOsdOverlay::applyBlurBehind(qreal drawX, qreal animAlpha)
{
    if (!m_window) {
        return;
    }
#if defined(CLIPSTUDIO_HAS_KWINDOWSYSTEM)
    const bool wantBlur = m_blurActive && (animAlpha >= kBlurVisibilityAlphaThreshold);
    if (wantBlur) {
        const QRectF cardRect(
            drawX + m_logicalPad,
            m_logicalPad,
            m_logicalCardSize.width(),
            m_logicalCardSize.height());
        const QRegion pillRegion = buildPillRegion(cardRect)
            .intersected(QRect(0, 0, m_window->width(), m_window->height()));
        if (!m_lastBlurEnabled || !m_blurInitialized || pillRegion != m_lastBlurRegion) {
            KWindowEffects::enableBlurBehind(m_window.get(), true, pillRegion);
            m_lastBlurEnabled = true;
            m_lastBlurRegion = pillRegion;
            m_blurInitialized = true;
        }
    } else if (m_lastBlurEnabled || !m_blurInitialized) {
        KWindowEffects::enableBlurBehind(m_window.get(), false);
        m_lastBlurEnabled = false;
        m_lastBlurRegion = {};
        m_blurInitialized = true;
    }
#else
    Q_UNUSED(drawX);
    Q_UNUSED(animAlpha);
#endif
}

void LinuxOsdOverlay::presentFrame(qreal animAlpha, qreal slideLogical)
{
    if (!m_window || m_cachedCardImage.isNull()) {
        return;
    }
    const qreal drawX = m_baseDrawX + slideLogical;
    m_window->setFrame(m_cachedCardImage, drawX, animAlpha);
    if (!m_window->isVisible()) {
        m_window->show();
    }
    applyBlurBehind(drawX, animAlpha);
}

void LinuxOsdOverlay::showToast(const NativeOsdOverlay::ToastSpec& spec)
{
    if (!m_supported) {
        return;
    }

    const QString pos = spec.position.trimmed().toLower();
    const bool nextIsLeft = (pos == QStringLiteral("top_left") || pos == QStringLiteral("bottom_left"));
    const bool nextIsBottom = (pos == QStringLiteral("bottom_left") || pos == QStringLiteral("bottom_right"));
    const bool wasVisible = (m_phase != AnimPhase::Hidden && m_window && m_window->isVisible());
    const bool sameCorner = wasVisible && (nextIsLeft == m_isLeft) && (nextIsBottom == m_isBottom);

    if (wasVisible && !sameCorner) {
        destroyWindow();
    }

    m_activeSpec = spec;
    m_activeSpec.durationMs = std::clamp(spec.durationMs, 800, 10000);
    m_activeSpec.opacityPercent = std::clamp(spec.opacityPercent, 40, 100);
    m_activeSpec.blurLevel = ConfigManager::normalizeOsdBlur(spec.blurLevel);

    m_isLeft = nextIsLeft;
    m_isBottom = nextIsBottom;
    m_isReplacing = sameCorner;

    m_blurActive = (m_activeSpec.blurLevel != QStringLiteral("off")) && isCompositorBlurAvailable();
    m_renderSpec = m_activeSpec;
    if (!m_blurActive) {
        m_renderSpec.blurLevel = QStringLiteral("off");
    }

    ensureWindow();
    if (!m_blurActive && m_activeSpec.blurLevel != QStringLiteral("off") && isCompositorBlurAvailable()) {
        m_blurActive = true;
        m_renderSpec.blurLevel = m_activeSpec.blurLevel;
    }
    m_dpr = currentDpr();
    if (m_isX11) {
        if (QScreen* screen = QGuiApplication::screenAt(QCursor::pos())) {
            m_dpr = std::clamp(screen->devicePixelRatio(), 1.0, 3.0);
        }
    }

    const qreal s = NativeOsdOverlay::scaleForPreset(m_activeSpec.sizePreset);
    m_logicalPad = qRound(10.0 * s);
    m_marginLogical = qRound(kCornerMarginLogical * s);
    m_lastProgressPx = -1;

    renderCardForProgress(1.0);
    if (m_cachedCardImage.isNull() || m_logicalCardSize.isEmpty()) {
        return;
    }

    const int outerSpan = std::max(m_marginLogical, m_logicalPad);
    const QSize winSize(
        m_logicalCardSize.width() + m_logicalPad + outerSpan,
        m_logicalCardSize.height() + 2 * m_logicalPad);
    m_baseDrawX = m_isLeft ? static_cast<qreal>(m_marginLogical - m_logicalPad) : 0.0;

    configureWindowPlacement(winSize);

    m_phase = AnimPhase::Entering;
    m_phaseClock.restart();

    const qreal initialAlpha = m_isReplacing ? 0.5 : 0.0;
    const qreal slideMag = (m_isReplacing ? kReplaceSlideLogical : kEnterSlideLogical) * s;
    const qreal initialSlide = m_isLeft ? -slideMag : slideMag;
    presentFrame(initialAlpha, initialSlide);
    m_animTimer->start(kAnimTickMs);
}

void LinuxOsdOverlay::dismiss(bool immediate)
{
    if (m_phase == AnimPhase::Hidden) {
        return;
    }
    if (immediate) {
        if (m_animTimer) {
            m_animTimer->stop();
        }
        m_phase = AnimPhase::Hidden;
        m_isReplacing = false;
        destroyWindow();
        return;
    }
    if (m_phase != AnimPhase::Exiting) {
        m_phase = AnimPhase::Exiting;
        m_phaseClock.restart();
        renderCardForProgress(0.0);
        m_animTimer->start(kAnimTickMs);
    }
}

void LinuxOsdOverlay::onAnimTick()
{
    if (!m_blurActive && m_activeSpec.blurLevel != QStringLiteral("off") && isCompositorBlurAvailable()) {
        m_blurActive = true;
        m_renderSpec.blurLevel = m_activeSpec.blurLevel;
        const qreal progress = (m_phase == AnimPhase::Entering)
            ? 1.0
            : (m_phase == AnimPhase::Exiting
                ? 0.0
                : (1.0 - std::clamp(
                    static_cast<qreal>(m_phaseClock.elapsed()) / static_cast<qreal>(m_activeSpec.durationMs),
                    0.0,
                    1.0)));
        renderCardForProgress(progress);
        m_lastProgressPx = -1;
    }

    const qint64 elapsedMs = m_phaseClock.elapsed();
    const qreal s = NativeOsdOverlay::scaleForPreset(m_activeSpec.sizePreset);

    if (m_phase == AnimPhase::Entering) {
        const int dur = m_isReplacing ? kReplaceDurationMs : kEnterDurationMs;
        const qreal t = std::clamp(static_cast<qreal>(elapsedMs) / static_cast<qreal>(dur), 0.0, 1.0);
        const qreal eased = easeOutCubic(t);
        const qreal alpha = m_isReplacing ? (0.5 + 0.5 * eased) : eased;
        const qreal slideMax = (m_isReplacing ? kReplaceSlideLogical : kEnterSlideLogical) * s;
        const qreal slideMag = (1.0 - eased) * slideMax;
        const qreal slide = m_isLeft ? -slideMag : slideMag;
        presentFrame(alpha, slide);

        if (t >= 1.0) {
            m_phase = AnimPhase::Holding;
            m_isReplacing = false;
            m_phaseClock.restart();
            m_animTimer->start(kHoldTickMs);
        }
        return;
    }

    if (m_phase == AnimPhase::Holding) {
        const qreal frac = 1.0 - std::clamp(
            static_cast<qreal>(elapsedMs) / static_cast<qreal>(m_activeSpec.durationMs),
            0.0,
            1.0);
        const int progressPx = qRound(frac * m_logicalCardSize.width() * m_dpr);
        if (progressPx != m_lastProgressPx) {
            m_lastProgressPx = progressPx;
            renderCardForProgress(frac);
            presentFrame(1.0, 0.0);
        }
        if (elapsedMs >= m_activeSpec.durationMs) {
            m_phase = AnimPhase::Exiting;
            m_phaseClock.restart();
            renderCardForProgress(0.0);
            m_animTimer->start(kAnimTickMs);
        }
        return;
    }

    if (m_phase == AnimPhase::Exiting) {
        const qreal t = std::clamp(
            static_cast<qreal>(elapsedMs) / static_cast<qreal>(kExitDurationMs),
            0.0,
            1.0);
        if (t >= 1.0) {
            dismiss(true);
            return;
        }
        const qreal eased = easeInCubic(t);
        const qreal slideMag = eased * kExitSlideLogical * s;
        const qreal slide = m_isLeft ? -slideMag : slideMag;
        const qreal alpha = 1.0 - eased;
        presentFrame(alpha, slide);
    }
}

}
