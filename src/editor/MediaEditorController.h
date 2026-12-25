#pragma once

#include "library/Database.h"

#include <QImage>
#include <QObject>
#include <QRect>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

namespace fragman {

class ConfigManager;
class LibraryModel;
class Thumbnailer;

class MediaEditorController : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool hasMedia READ hasMedia NOTIFY mediaChanged)
    Q_PROPERTY(qint64 mediaId READ mediaId NOTIFY mediaChanged)
    Q_PROPERTY(QString filePath READ filePath NOTIFY mediaChanged)
    Q_PROPERTY(QUrl fileUrl READ fileUrl NOTIFY mediaChanged)
    Q_PROPERTY(QString fileName READ fileName NOTIFY mediaChanged)
    Q_PROPERTY(QString mediaType READ mediaType NOTIFY mediaChanged)
    Q_PROPERTY(bool isVideo READ isVideo NOTIFY mediaChanged)
    Q_PROPERTY(bool isScreenshot READ isScreenshot NOTIFY mediaChanged)
    Q_PROPERTY(QString gameName READ gameName NOTIFY mediaChanged)
    Q_PROPERTY(QString title READ title NOTIFY mediaChanged)
    // Names of the programs heard on every audio track, by track title. Empty for clips without that information.
    Q_PROPERTY(QVariantMap audioPrograms READ audioPrograms NOTIFY mediaChanged)
    Q_PROPERTY(QString subtitle READ subtitle NOTIFY mediaChanged)
    Q_PROPERTY(int width READ width NOTIFY mediaChanged)
    Q_PROPERTY(int height READ height NOTIFY mediaChanged)
    Q_PROPERTY(qint64 durationMs READ durationMs NOTIFY mediaChanged)
    Q_PROPERTY(qint64 fileSizeBytes READ fileSizeBytes NOTIFY mediaChanged)
    Q_PROPERTY(bool favorite READ favorite NOTIFY mediaChanged)
    Q_PROPERTY(QVariantList bookmarks READ bookmarks NOTIFY bookmarksChanged)

    Q_PROPERTY(bool cropEnabled READ cropEnabled NOTIFY cropChanged)
    Q_PROPERTY(qreal cropX READ cropX NOTIFY cropChanged)
    Q_PROPERTY(qreal cropY READ cropY NOTIFY cropChanged)
    Q_PROPERTY(qreal cropW READ cropW NOTIFY cropChanged)
    Q_PROPERTY(qreal cropH READ cropH NOTIFY cropChanged)
    Q_PROPERTY(QRect cropPixelRect READ cropPixelRect NOTIFY cropChanged)
    Q_PROPERTY(QString cropDimensionsText READ cropDimensionsText NOTIFY cropChanged)

    Q_PROPERTY(qint64 trimStartMs READ trimStartMs NOTIFY trimChanged)
    Q_PROPERTY(qint64 trimEndMs READ trimEndMs NOTIFY trimChanged)
    Q_PROPERTY(bool hasTrimRange READ hasTrimRange NOTIFY trimChanged)
    Q_PROPERTY(qint64 trimmedDurationMs READ trimmedDurationMs NOTIFY trimChanged)
    Q_PROPERTY(QString formattedTrimRange READ formattedTrimRange NOTIFY trimChanged)
    Q_PROPERTY(qint64 currentPlaybackMs READ currentPlaybackMs WRITE setCurrentPlaybackMs NOTIFY currentPlaybackMsChanged)

    Q_PROPERTY(bool hasPreviousMedia READ hasPreviousMedia NOTIFY navigationChanged)
    Q_PROPERTY(bool hasNextMedia READ hasNextMedia NOTIFY navigationChanged)
    Q_PROPERTY(int mediaPositionIndex READ mediaPositionIndex NOTIFY navigationChanged)
    Q_PROPERTY(int mediaTotalCount READ mediaTotalCount NOTIFY navigationChanged)
    Q_PROPERTY(QString previousMediaTitle READ previousMediaTitle NOTIFY navigationChanged)
    Q_PROPERTY(QString nextMediaTitle READ nextMediaTitle NOTIFY navigationChanged)

public:
    explicit MediaEditorController(
        Database* db,
        LibraryModel* libraryModel,
        Thumbnailer* thumbnailer,
        ConfigManager* config,
        QObject* parent = nullptr);

    bool hasMedia() const;
    qint64 mediaId() const;
    QString filePath() const;
    QUrl fileUrl() const;
    QString fileName() const;
    QString mediaType() const;
    bool isVideo() const;
    bool isScreenshot() const;
    QString gameName() const;
    QString title() const;
    QVariantMap audioPrograms() const;
    QString subtitle() const;
    int width() const;
    int height() const;
    qint64 durationMs() const;
    qint64 fileSizeBytes() const;
    bool favorite() const;
    QVariantList bookmarks() const;

    bool cropEnabled() const;
    qreal cropX() const;
    qreal cropY() const;
    qreal cropW() const;
    qreal cropH() const;
    QRect cropPixelRect() const;
    QString cropDimensionsText() const;

    qint64 trimStartMs() const;
    qint64 trimEndMs() const;
    bool hasTrimRange() const;
    qint64 trimmedDurationMs() const;
    QString formattedTrimRange() const;
    qint64 currentPlaybackMs() const;

    bool hasPreviousMedia() const;
    bool hasNextMedia() const;
    int mediaPositionIndex() const;
    int mediaTotalCount() const;
    QString previousMediaTitle() const;
    QString nextMediaTitle() const;

    Q_INVOKABLE bool openMedia(qint64 mediaId);
    Q_INVOKABLE bool openPreviousMedia();
    Q_INVOKABLE bool openNextMedia();
    Q_INVOKABLE void closeMedia();
    Q_INVOKABLE void toggleFavorite();
    Q_INVOKABLE void setTitle(const QString& title);
    void refreshCurrent();

    Q_INVOKABLE qint64 addBookmark(qint64 timestampMs, const QString& label = {});
    Q_INVOKABLE bool removeBookmark(qint64 bookmarkId);
    Q_INVOKABLE qint64 nextBookmarkMs(qint64 currentMs) const;
    Q_INVOKABLE qint64 prevBookmarkMs(qint64 currentMs) const;

    Q_INVOKABLE void setCropNormalized(qreal x, qreal y, qreal w, qreal h);
    Q_INVOKABLE void resetCrop();
    Q_INVOKABLE void applyAspectCrop(qreal aspectRatio);

    Q_INVOKABLE void syncDurationMs(qint64 durationMs);
    Q_INVOKABLE void setCurrentPlaybackMs(qint64 ms);
    Q_INVOKABLE void setTrimStartMs(qint64 ms);
    Q_INVOKABLE void setTrimEndMs(qint64 ms);
    Q_INVOKABLE void setTrimRangeMs(qint64 startMs, qint64 endMs);
    Q_INVOKABLE void resetTrim();

    Q_INVOKABLE QString saveEditedScreenshot(
        int targetWidth,
        int targetHeight,
        bool overwriteOriginal = false);
    Q_INVOKABLE QString saveMarkup(const QVariantList& strokes);

signals:
    void mediaChanged();
    void bookmarksChanged();
    void cropChanged();
    void trimChanged();
    void currentPlaybackMsChanged();
    void navigationChanged();
    void screenshotEditedSaved(const QString& filePath);

private:
    QString storeScreenshot(const QImage& edited, bool overwriteOriginal, const QString& suffix);
    void reloadBookmarks();
    void refreshNavigationContext();
    static QString formatTimestampMs(qint64 ms);

    Database* m_db = nullptr;
    LibraryModel* m_libraryModel = nullptr;
    Thumbnailer* m_thumbnailer = nullptr;
    ConfigManager* m_config = nullptr;

    bool m_hasMedia = false;
    MediaItem m_current;
    QList<BookmarkItem> m_bookmarks;

    bool m_cropEnabled = false;
    qreal m_cropX = 0.0;
    qreal m_cropY = 0.0;
    qreal m_cropW = 1.0;
    qreal m_cropH = 1.0;

    qint64 m_trimStartMs = 0;
    qint64 m_trimEndMs = 0;
    qint64 m_currentPlaybackMs = 0;

    qint64 m_prevMediaId = 0;
    qint64 m_nextMediaId = 0;
    int m_mediaPositionIndex = 0;
    int m_mediaTotalCount = 0;
    QString m_prevMediaTitle;
    QString m_nextMediaTitle;
};

}
