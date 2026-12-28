#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QQuickImageProvider>
#include <QString>
#include <QThreadPool>
#include <QUrl>

#include <atomic>
#include <memory>

namespace fragman {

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
    Q_PROPERTY(qint64 posterId READ posterId NOTIFY posterChanged)
    Q_PROPERTY(QUrl posterUrl READ posterUrl NOTIFY posterChanged)
    Q_PROPERTY(bool copying READ isCopying NOTIFY copyStateChanged)

public:
    ClipMedia(Database* db, ExportQueue* exports, LibraryModel* library, QString cacheDir, QObject* parent = nullptr);
    ~ClipMedia() override;

    QList<qreal> waveform() const;
    qint64 posterId() const;
    QUrl posterUrl() const;
    bool isCopying() const;
    bool ownsJob(int jobId) const;

    Q_INVOKABLE void loadWaveform(qint64 mediaId);
    // A picture large enough for the home page; the library thumbnails are made for small cards.
    Q_INVOKABLE void loadPoster(qint64 mediaId);
    Q_INVOKABLE void copyRange(qint64 mediaId, qint64 startMs, qint64 endMs, int targetSizeMb = 0);
    Q_INVOKABLE void copyMedia(qint64 mediaId);
    // Puts a copy on the desktop, or in the given folder.
    Q_INVOKABLE void saveCopy(qint64 mediaId, const QString& folder = {});
    // Starts dragging the files out of the window, onto the desktop or into another program.
    Q_INVOKABLE void dragOut(const QVariantList& mediaIds);
    Q_INVOKABLE void copyText(const QString& text) const;
    Q_INVOKABLE static QString backdropUrl(const QString& thumbnailUrl);

    static QByteArray readWaveform(const QString& sourcePath, const std::atomic<bool>* cancelled = nullptr);

signals:
    void waveformChanged();
    void posterChanged();
    void copyStateChanged();
    void copied(qint64 mediaId);
    void copyFailed(qint64 mediaId);
    void copySaved(qint64 mediaId);
    void copySaveFailed(qint64 mediaId);

private:
    void applyWaveform(qint64 mediaId, const QByteArray& levels);
    void trimCache() const;

    Database* m_db = nullptr;
    ExportQueue* m_exports = nullptr;
    LibraryModel* m_library = nullptr;
    QString m_cacheDir;
    QThreadPool m_pool;
    QThreadPool m_posterPool;
    QThreadPool m_savePool;
    qint64 m_waveformId = 0;
    QList<qreal> m_waveform;
    qint64 m_posterId = 0;
    QUrl m_posterUrl;
    // Set once another clip is shown, so that nothing keeps working for the former one.
    std::shared_ptr<std::atomic<bool>> m_waveformCancel;
    std::shared_ptr<std::atomic<bool>> m_posterCancel;
    int m_copyJobId = 0;
    qint64 m_copyMediaId = 0;
    QString m_copyKey;
    QHash<QString, QString> m_copiedRanges;
};

}
