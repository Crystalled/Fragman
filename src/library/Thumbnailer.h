#pragma once

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <QThreadPool>

#include <atomic>
#include <utility>

namespace fragman {

class Thumbnailer : public QObject {
    Q_OBJECT

public:
    explicit Thumbnailer(QString cacheDir = {}, QObject* parent = nullptr);
    ~Thumbnailer() override;

    void setCacheDirectory(const QString& cacheDir);
    QString cacheDirectory() const;
    QString thumbnailPathFor(qint64 mediaId) const;

    // Whatever is asked for from here on is made before what still waits from earlier batches.
    void beginBatch();
    void requestThumbnail(qint64 mediaId, const QString& sourcePath, const QString& mediaType);
    void requestVideoInfo(qint64 mediaId, const QString& sourcePath);
    void waitForDone();
    void discard(qint64 mediaId);
    void removeOrphans(const QSet<qint64>& knownIds);

    static bool generateImageThumbnail(
        const QString& srcPath,
        const QString& destPath,
        int targetW = 320,
        int targetH = 180);

    static bool generateVideoThumbnail(
        const QString& srcPath,
        const QString& destPath,
        const QString& ffmpegPath = {},
        int targetW = 320,
        int targetH = 180,
        const std::atomic_bool* cancel = nullptr);

    struct VideoInfo {
        qint64 durationMs = 0;
        int width = 0;
        int height = 0;
        bool hdr = false;
    };
    static VideoInfo probeVideo(const QString& path);

    static QString resolveFfmpegExecutable();
    static QProcessEnvironment childEnvironment(const QString& program);

signals:
    void videoInfoReady(qint64 mediaId, qint64 durationMs, int width, int height);
    void thumbnailReady(qint64 mediaId, const QString& thumbnailPath);

private:
    static QString resolveDefaultCacheDir();
    bool markFinished(qint64 mediaId, bool ok);
    static bool runVideoThumbnail(
        const QString& srcPath,
        const QString& destPath,
        const QString& ffmpegPath,
        int targetW,
        int targetH,
        bool hdr,
        const std::atomic_bool* cancel);
    void announceVideoInfo(qint64 mediaId, const VideoInfo& info);

    QString m_cacheDir;
    QThreadPool m_pool;
    mutable QMutex m_mutex;
    QSet<qint64> m_inFlight;
    QHash<qint64, qint64> m_probed;
    QSet<qint64> m_ready;
    QSet<qint64> m_discarded;
    QHash<qint64, std::pair<qint64, qint64>> m_failed;
    std::atomic_bool m_stopping{false};
    int m_batch = 0;
};

}
