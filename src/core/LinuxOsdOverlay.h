#pragma once

#include "core/NativeOsdOverlay.h"

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QRegion>
#include <QSize>
#include <QString>

#include <memory>

class QTimer;

namespace clipstudio {

class OsdRasterWindow;

class LinuxOsdOverlay final : public QObject {
    Q_OBJECT

public:
    explicit LinuxOsdOverlay(QObject* parent = nullptr);
    ~LinuxOsdOverlay() override;

    bool isSupported() const;
    bool isVisible() const;

    void showToast(const NativeOsdOverlay::ToastSpec& spec);
    void dismiss(bool immediate = false);

private:
    enum class AnimPhase {
        Hidden,
        Entering,
        Holding,
        Exiting,
    };

    void onAnimTick();
    void ensureWindow();
    void destroyWindow();
    void configureWindowPlacement(const QSize& winSize);
    void renderCardForProgress(qreal progressFraction);
    void presentFrame(qreal animAlpha, qreal slideLogical);
    void applyBlurBehind(qreal drawX, qreal animAlpha);
    qreal currentDpr() const;
    bool isCompositorBlurAvailable() const;

    QTimer* m_animTimer = nullptr;
    QElapsedTimer m_phaseClock;
    NativeOsdOverlay::ToastSpec m_activeSpec;
    NativeOsdOverlay::ToastSpec m_renderSpec;
    AnimPhase m_phase = AnimPhase::Hidden;

    bool m_supported = false;
    bool m_useLayerShell = false;
    bool m_isX11 = false;
    bool m_blurActive = false;
    bool m_blurInitialized = false;
    bool m_lastBlurEnabled = false;
    QRegion m_lastBlurRegion;

    bool m_isLeft = false;
    bool m_isBottom = false;
    bool m_isReplacing = false;

    QImage m_cachedCardImage;
    QSize m_logicalCardSize;
    int m_logicalPad = 10;
    int m_marginLogical = 20;
    qreal m_baseDrawX = 0.0;
    qreal m_dpr = 1.0;
    int m_lastProgressPx = -1;

    std::unique_ptr<OsdRasterWindow> m_window;
};

}
