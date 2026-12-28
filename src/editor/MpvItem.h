#pragma once

#include <QImage>
#include <QList>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <QVariantList>

#include <atomic>
#include <optional>

class QSGSimpleTextureNode;
class QTimer;

struct mpv_handle;
struct mpv_render_context;
struct mpv_node;

namespace fragman {

class ScrubFrames;

class MpvItem : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool available READ isAvailable CONSTANT)
    Q_PROPERTY(QUrl source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(bool loaded READ isLoaded NOTIFY loadedChanged)
    Q_PROPERTY(bool playing READ isPlaying NOTIFY playingChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(double playbackSpeed READ playbackSpeed WRITE setPlaybackSpeed NOTIFY playbackSpeedChanged)
    Q_PROPERTY(bool muted READ isMuted WRITE setMuted NOTIFY mutedChanged)
    Q_PROPERTY(bool hwdecDisabled READ hwdecDisabled WRITE setHwdecDisabled NOTIFY hwdecDisabledChanged)
    Q_PROPERTY(bool trimRangeActive READ trimRangeActive WRITE setTrimRangeActive NOTIFY trimBoundsChanged)
    Q_PROPERTY(double trimStartSec READ trimStartSec WRITE setTrimStartSec NOTIFY trimBoundsChanged)
    Q_PROPERTY(double trimEndSec READ trimEndSec WRITE setTrimEndSec NOTIFY trimBoundsChanged)
    Q_PROPERTY(qreal zoomLevel READ zoomLevel WRITE setZoomLevel NOTIFY zoomPanChanged)
    Q_PROPERTY(qreal panX READ panX WRITE setPanX NOTIFY zoomPanChanged)
    Q_PROPERTY(qreal panY READ panY WRITE setPanY NOTIFY zoomPanChanged)
    Q_PROPERTY(QVariantList audioTracks READ audioTracks NOTIFY audioTracksChanged)

public:
    struct AudioTrackEntry {
        int id = 0;
        QString title;
        QString lang;
        QString codec;
        int channels = 2;
        bool enabled = true;
        double gainDb = 0.0;
    };

    explicit MpvItem(QQuickItem* parent = nullptr);
    ~MpvItem() override;

    bool isAvailable() const;
    QUrl source() const;
    bool isLoaded() const;
    bool isPlaying() const;
    double position() const;
    double duration() const;
    double volume() const;
    double playbackSpeed() const;
    bool isMuted() const;
    bool hwdecDisabled() const;
    bool trimRangeActive() const;
    double trimStartSec() const;
    double trimEndSec() const;
    qreal zoomLevel() const;
    qreal panX() const;
    qreal panY() const;
    QVariantList audioTracks() const;

    void setSource(const QUrl& url);
    void setVolume(double volume);
    void setPlaybackSpeed(double speed);
    void setMuted(bool muted);
    void setHwdecDisabled(bool disabled);
    void setTrimRangeActive(bool active);
    void setTrimStartSec(double sec);
    void setTrimEndSec(double sec);
    void setZoomLevel(qreal zoom);
    void setPanX(qreal pan);
    void setPanY(qreal pan);

    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void togglePlayPause();
    Q_INVOKABLE void seek(double seconds);
    Q_INVOKABLE void seekRelative(double deltaSeconds);
    // For dragging along the timeline. Shows the small pictures from prepareScrub() when they are there
    // and the exact one once the pointer rests. The last call of a drag passes settled.
    Q_INVOKABLE void prepareScrub();
    Q_INVOKABLE void scrub(double seconds, bool settled);
    Q_INVOKABLE void stepFrameForward();
    Q_INVOKABLE void stepFrameBackward();
    Q_INVOKABLE void stop();

    Q_INVOKABLE void zoomBy(qreal factor);
    Q_INVOKABLE void zoomAt(qreal factor, qreal normX, qreal normY);
    Q_INVOKABLE void panBy(qreal dx, qreal dy);
    Q_INVOKABLE void resetZoomPan();

    Q_INVOKABLE void setTrackEnabled(int trackId, bool enabled);
    Q_INVOKABLE void previewTrackGainDb(int trackId, double gainDb);
    Q_INVOKABLE void setTrackGainDb(int trackId, double gainDb);

    static QString buildAudioMixFilter(const QList<AudioTrackEntry>& tracks);
    static qreal maxPanForZoom(qreal zoom);

signals:
    void sourceChanged();
    void loadedChanged();
    void playingChanged();
    void positionChanged();
    void durationChanged();
    void volumeChanged();
    void playbackSpeedChanged();
    void mutedChanged();
    void hwdecDisabledChanged();
    void trimBoundsChanged();
    void zoomPanChanged();
    void audioTracksChanged();
    void playbackError(const QString& message);

protected:
    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void releaseResources() override;

private slots:
    void processMpvEvents();
    void requestFrameUpdate();

private:
    void initMpv();
    void destroyMpv();
    void loadPendingSource();
    bool hasEffectiveTrimRange() const;
    void scheduleTrimClamp();
    void applyTrimClampNow();
    void seekExact(double seconds);
    void setPaused(bool paused);
    void setMpvText(const char* name, const QByteArray& value);
    void fileLoaded();
    void sendScrub(double seconds);
    void scrubArrived();
    void finishScrub();
    void showScrubFrame(const QByteArray& jpeg);
    void hideScrubImage();
    void readTracks(const mpv_node* node);
    void readVideoSize(const mpv_node* node);
    bool updateTrackGainDbInternal(int trackId, double gainDb, bool applyNow);
    void applyAudioMixing(bool restorePosition = true);
    QRectF computeZoomedNodeRect() const;
    QSize renderSize() const;
    QSize wantedSize() const;
    void showImage(QSGSimpleTextureNode* node, const QImage& image);
    void handlePropertyChange(const char* name, int format, void* data);

    static void onMpvEvents(void* ctx);
    static void onMpvUpdate(void* ctx);

    mpv_handle* m_mpv = nullptr;
    mpv_render_context* m_renderCtx = nullptr;
    std::atomic<bool> m_destroying{false};
    std::atomic<bool> m_frameDirty{true};
    std::atomic<bool> m_updatePending{false};
    std::atomic<bool> m_eventsPending{false};
    bool m_available = false;

    QUrl m_source;
    bool m_loaded = false;
    bool m_playing = false;
    bool m_stopped = true;
    double m_position = 0.0;
    double m_duration = 0.0;
    double m_volume = 100.0;
    double m_playbackSpeed = 1.0;
    bool m_muted = false;
    bool m_hwdecDisabled = true;
    bool m_eofReached = false;
    bool m_initialLoadResetPending = false;
    bool m_postLoadRestartPending = false;
    qint64 m_postLoadGuardUntilMs = 0;
    int m_postLoadSnapCount = 0;
    bool m_scrubbing = false;
    bool m_scrubSettled = false;
    bool m_scrubInFlight = false;
    bool m_resumeAfterScrub = false;
    std::optional<double> m_nextScrub;
    QImage m_scrubImage;
    ScrubFrames* m_scrubFrames = nullptr;
    bool m_scrubImageShown = false;
    QByteArray m_gamma;
    QUrl m_trackNamesOf;
    QStringList m_trackNames;
    quint64 m_loadRound = 0;
    bool m_hdrFilter = false;
    QThreadPool m_scrubDecoder;
    QByteArray m_nextScrubFrame;
    bool m_scrubDecoding = false;
    int m_scrubRound = 0;
    QTimer* m_scrubRest = nullptr;
    QTimer* m_scrubGuard = nullptr;
    bool m_trimRangeActive = false;
    double m_trimStartSec = 0.0;
    double m_trimEndSec = 0.0;
    qint64 m_lastTrimLoopSeekMs = 0;
    qreal m_zoomLevel = 1.0;
    qreal m_panX = 0.0;
    qreal m_panY = 0.0;
    QList<AudioTrackEntry> m_audioTracks;
    QTimer* m_audioMixTimer = nullptr;
    QTimer* m_trimClampTimer = nullptr;
    bool m_previewGainDirty = false;
    bool m_needsBufferClear = true;
    QImage m_swBuffer;
    QSize m_videoSize;
};

}
