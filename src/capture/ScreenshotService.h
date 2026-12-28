#pragma once

#include <QImage>
#include <QObject>
#include <QPair>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QScreen>
#include <QString>

#include <functional>

namespace fragman {

class ConfigManager;
class ICaptureBackend;
struct ActiveWindowInfo;

class ScreenshotService : public QObject {
    Q_OBJECT

public:
    struct CaptureResult {
        bool ok = false;
        bool cancelled = false;
        QString filePath;
        QString format;
        int width = 0;
        int height = 0;
        qint64 fileSizeBytes = 0;
        QString gameName;
        QString windowTitle;
        QString errorMessage;
    };

    using FrameProvider = std::function<QImage()>;

    explicit ScreenshotService(
        ConfigManager* config,
        ICaptureBackend* backend = nullptr,
        QObject* parent = nullptr);

    void setFrameProvider(FrameProvider provider);

    CaptureResult captureFullscreen();
    CaptureResult captureRegion();
    CaptureResult captureRegion(const QRect& regionOverride);

    struct EditShot {
        QImage image;
        QPointer<QScreen> screen;
        bool cancelled = false;
    };

    // The area the user drags, or the screen they click, kept back until it is saved or copied.
    EditShot grabForEditing();
    CaptureResult saveEdited(const QImage& image);
    // The screen in use, which Wayland does not tell through the pointer.
    static QScreen* activeScreen();
    bool busy() const { return m_captureInProgress; }
    // Ends a selection or a question of the desktop that is still open.
    static void cancel();
    static void copyImage(const QImage& image);

    static QRect normalizeSelectionRect(const QPoint& start, const QPoint& end, const QRect& bounds);
    static QPair<QString, QString> resolveFormatAndExtension(const QString& configuredFormat);

signals:
    void screenshotCaptured(const fragman::ScreenshotService::CaptureResult& result);

private:
    QImage grabVirtualDesktop(QRect* virtualBoundsOut = nullptr) const;
    // With clicked, a click without dragging ends the selection too and sets it.
    QRect runNativeRegionSelector(const QImage& desktopImage, const QRect& virtualBounds, bool* clicked = nullptr) const;
    CaptureResult runCapture(const std::function<CaptureResult(const ActiveWindowInfo&)>& capture);
    CaptureResult saveImage(const QImage& image, const ActiveWindowInfo& winInfo);
    QString buildScreenshotPath(const QString& gameName, const QString& extension) const;

    ConfigManager* m_config = nullptr;
    ICaptureBackend* m_backend = nullptr;
    FrameProvider m_frameProvider;
    bool m_captureInProgress = false;
    // The window that was in front when the picture for editing was taken.
    QString m_editedProcess;
    QString m_editedTitle;
};

}
