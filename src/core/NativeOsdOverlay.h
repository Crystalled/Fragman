#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QRect>
#include <QSize>
#include <QString>
#include <QtGlobal>

#include <memory>

class QTimer;

namespace clipstudio {

#ifdef __linux__
class LinuxOsdOverlay;
#endif

class NativeOsdOverlay final : public QObject {
    Q_OBJECT

public:
    struct ToastSpec {
        QString title;
        QString detail;
        QString kind = QStringLiteral("info");
        QString progressStyle = QStringLiteral("ring");
        QString position = QStringLiteral("top_right");
        int durationMs = 2500;
        int opacityPercent = 92;
        QString sizePreset = QStringLiteral("normal");
        QString fontFamily = QStringLiteral("Segoe UI");
        bool glassEffect = false;
        QString blurLevel = QStringLiteral("off");
    };

    explicit NativeOsdOverlay(QObject* parent = nullptr);
    ~NativeOsdOverlay() override;

    bool isSupported() const;
    bool isVisible() const;

    void showToast(const ToastSpec& spec);
    void dismiss(bool immediate = false);

    static qreal scaleForPreset(const QString& sizePreset);
    static QImage renderCardImage(
        const ToastSpec& spec,
        qreal progressFraction,
        qreal dpr,
        QSize* logicalCardSizeOut = nullptr,
        const QImage& backdropImage = QImage());

    static QImage processBackdrop(
        const QImage& raw,
        const QRect& cardRectInRaw,
        const QString& blurLevel,
        qreal scale);

private:
    enum class AnimPhase {
        Hidden,
        Entering,
        Holding,
        Exiting,
    };

    void onAnimTick();

#ifdef _WIN32
    bool ensureNativeWindow();
    void destroyNativeWindow();
    bool ensureDibSurface(int pixelWidth, int pixelHeight);
    void releaseDibSurface();
    void updateMonitorPlacement();
    void renderPhaseFrame(qreal progressFraction, qreal animAlpha, int slidePx);
#endif

    QTimer* m_animTimer = nullptr;
    QElapsedTimer m_phaseClock;
    ToastSpec m_activeSpec;
    AnimPhase m_phase = AnimPhase::Hidden;
    bool m_supported = false;

    QImage m_baseCardImage;
    QSize m_logicalCardSize;
    int m_logicalPad = 10;
    qreal m_dpr = 1.0;
    int m_lastProgressPx = -1;

#ifdef _WIN32
    void* m_hwnd = nullptr;
    void* m_memDc = nullptr;
    void* m_dibBitmap = nullptr;
    void* m_prevBitmap = nullptr;
    void* m_dibBits = nullptr;
    int m_dibWidth = 0;
    int m_dibHeight = 0;
    int m_anchorX = 0;
    int m_anchorY = 0;
    bool m_isLeft = false;
    bool m_windowShown = false;
    bool m_needsTopmostRaise = false;
#elif defined(__linux__)
    std::unique_ptr<LinuxOsdOverlay> m_linuxOsd;
#endif
};

}
