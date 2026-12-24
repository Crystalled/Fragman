#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QQuickImageProvider>
#include <QString>
#include <QThreadPool>
#include <QUrl>

#include <atomic>

namespace clipstudio {

class Database;
class ExportQueue;
class LibraryModel;

class BackdropProvider : public QQuickImageProvider {
public:
    BackdropProvider();
    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;
    static QImage blurred(const QImage& source);
};

class ClipMedia : public QObject {
    Q_OBJECT

    Q_PROPERTY(QList<qreal> waveform READ waveform NOTIFY waveformChanged)
    Q_PROPERTY(QUrl filmstrip READ filmstrip NOTIFY filmstripChanged)
    Q_PROPERTY(bool copying READ isCopying NOTIFY copyStateChanged)

public:
    ClipMedia(Database* db, ExportQueue* exports, LibraryModel* library, QString cacheDir, QObject* parent = nullptr);
    ~ClipMedia() override;

    QList<qreal> waveform() const;
    QUrl filmstrip() const;
    bool isCopying() const;
    bool ownsJob(int jobId) const;

    Q_INVOKABLE void loadWaveform(qint64 mediaId);
    Q_INVOKABLE void loadFilmstrip(qint64 mediaId);
    Q_INVOKABLE void copyRange(qint64 mediaId, qint64 startMs, qint64 endMs, int targetSizeMb = 0);
    Q_INVOKABLE void copyMedia(qint64 mediaId);
    Q_INVOKABLE void copyText(const QString& text) const;
    Q_INVOKABLE static QString backdropUrl(const QString& thumbnailUrl);

    static QByteArray readWaveform(const QString& sourcePath, const std::atomic<bool>* cancelled = nullptr);

    static bool renderFilmstrip(const QString& sourcePath, qint64 durationMs, const QString& outputPath,
                                const std::atomic<bool>* cancelled = nullptr);

signals:
    void filmstripChanged();
    void waveformChanged();
    void copyStateChanged();
    void copied(qint64 mediaId);
    void copyFailed(qint64 mediaId);

private:
    void applyWaveform(qint64 mediaId, const QByteArray& levels);
    void trimCache() const;

    Database* m_db = nullptr;
    ExportQueue* m_exports = nullptr;
    LibraryModel* m_library = nullptr;
    QString m_cacheDir;
    QThreadPool m_pool;
    std::atomic<bool> m_stopping{false};
    qint64 m_waveformId = 0;
    QList<qreal> m_waveform;
    qint64 m_filmstripId = 0;
    QUrl m_filmstrip;
    int m_copyJobId = 0;
    qint64 m_copyMediaId = 0;
    QString m_copyKey;
    QHash<QString, QString> m_copiedRanges;
};

}
