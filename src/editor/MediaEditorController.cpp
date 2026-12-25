#include "editor/MediaEditorController.h"
#include "capture/ScreenshotService.h"
#include "core/ConfigManager.h"
#include "library/LibraryModel.h"
#include "library/MediaText.h"
#include "library/Thumbnailer.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPolygonF>
#include <QSaveFile>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace fragman {

namespace {
constexpr qreal kMinNormalizedCrop = 0.05;
}

MediaEditorController::MediaEditorController(
    Database* db,
    LibraryModel* libraryModel,
    Thumbnailer* thumbnailer,
    ConfigManager* config,
    QObject* parent)
    : QObject(parent)
    , m_db(db)
    , m_libraryModel(libraryModel)
    , m_thumbnailer(thumbnailer)
    , m_config(config)
{
    if (m_libraryModel) {
        connect(m_libraryModel, &LibraryModel::countChanged, this, &MediaEditorController::refreshNavigationContext);
    }
}

bool MediaEditorController::hasMedia() const { return m_hasMedia; }
qint64 MediaEditorController::mediaId() const { return m_hasMedia ? m_current.id : 0; }
QString MediaEditorController::filePath() const { return m_hasMedia ? m_current.filePath : QString(); }
QUrl MediaEditorController::fileUrl() const { return m_hasMedia ? QUrl::fromLocalFile(m_current.filePath) : QUrl(); }
QString MediaEditorController::fileName() const { return m_hasMedia ? m_current.fileName : QString(); }
QString MediaEditorController::mediaType() const { return m_hasMedia ? m_current.mediaType : QString(); }
bool MediaEditorController::isVideo() const { return m_hasMedia && m_current.mediaType != QStringLiteral("screenshot"); }
bool MediaEditorController::isScreenshot() const { return m_hasMedia && m_current.mediaType == QStringLiteral("screenshot"); }
QString MediaEditorController::gameName() const { return m_hasMedia ? m_current.gameName : QString(); }
QString MediaEditorController::title() const { return m_hasMedia ? media_text::title(m_current) : QString(); }
QVariantMap MediaEditorController::audioPrograms() const
{
    return m_hasMedia ? QJsonDocument::fromJson(m_current.audioPrograms.toUtf8()).object().toVariantMap() : QVariantMap();
}
QString MediaEditorController::subtitle() const { return m_hasMedia ? media_text::subtitle(m_current) : QString(); }
int MediaEditorController::width() const { return m_hasMedia ? m_current.width : 0; }
int MediaEditorController::height() const { return m_hasMedia ? m_current.height : 0; }
qint64 MediaEditorController::durationMs() const { return m_hasMedia ? m_current.durationMs : 0; }
qint64 MediaEditorController::fileSizeBytes() const { return m_current.fileSizeBytes; }
bool MediaEditorController::favorite() const { return m_hasMedia && m_current.favorite; }

bool MediaEditorController::cropEnabled() const { return m_cropEnabled; }
qreal MediaEditorController::cropX() const { return m_cropX; }
qreal MediaEditorController::cropY() const { return m_cropY; }
qreal MediaEditorController::cropW() const { return m_cropW; }
qreal MediaEditorController::cropH() const { return m_cropH; }

qint64 MediaEditorController::trimStartMs() const { return m_trimStartMs; }

qint64 MediaEditorController::trimEndMs() const
{
    if (!m_hasMedia) {
        return 0;
    }
    return (m_trimEndMs > 0) ? m_trimEndMs : std::max<qint64>(0, m_current.durationMs);
}

bool MediaEditorController::hasTrimRange() const
{
    if (!isVideo()) {
        return false;
    }
    const qint64 endMs = trimEndMs();
    return (m_trimStartMs > 100) || (m_current.durationMs > 0 && endMs > 0 && endMs < m_current.durationMs - 100);
}

qint64 MediaEditorController::trimmedDurationMs() const
{
    if (!isVideo()) {
        return 0;
    }
    return std::max<qint64>(0, trimEndMs() - m_trimStartMs);
}

qint64 MediaEditorController::currentPlaybackMs() const
{
    return m_currentPlaybackMs;
}

bool MediaEditorController::hasPreviousMedia() const { return m_prevMediaId > 0; }
bool MediaEditorController::hasNextMedia() const { return m_nextMediaId > 0; }
int MediaEditorController::mediaPositionIndex() const { return m_mediaPositionIndex; }
int MediaEditorController::mediaTotalCount() const { return m_mediaTotalCount; }
QString MediaEditorController::previousMediaTitle() const { return m_prevMediaTitle; }
QString MediaEditorController::nextMediaTitle() const { return m_nextMediaTitle; }

void MediaEditorController::setCurrentPlaybackMs(qint64 ms)
{
    const qint64 clamped = std::max<qint64>(0, ms);
    if (m_currentPlaybackMs == clamped) {
        return;
    }
    m_currentPlaybackMs = clamped;
    emit currentPlaybackMsChanged();
}

QString MediaEditorController::formattedTrimRange() const
{
    if (!isVideo()) {
        return {};
    }
    return QStringLiteral("%1 - %2").arg(formatTimestampMs(m_trimStartMs), formatTimestampMs(trimEndMs()));
}

QRect MediaEditorController::cropPixelRect() const
{
    if (!m_hasMedia || m_current.width <= 0 || m_current.height <= 0) {
        return {};
    }
    const int x = std::clamp(static_cast<int>(std::lround(m_cropX * m_current.width)), 0, m_current.width - 2);
    const int y = std::clamp(static_cast<int>(std::lround(m_cropY * m_current.height)), 0, m_current.height - 2);
    const int w = std::clamp(static_cast<int>(std::lround(m_cropW * m_current.width)), 2, m_current.width - x);
    const int h = std::clamp(static_cast<int>(std::lround(m_cropH * m_current.height)), 2, m_current.height - y);
    return QRect(x, y, w, h);
}

QString MediaEditorController::cropDimensionsText() const
{
    const QRect r = cropPixelRect();
    if (r.isEmpty()) {
        return {};
    }
    return QStringLiteral("%1 \u00D7 %2").arg(r.width()).arg(r.height());
}

QVariantList MediaEditorController::bookmarks() const
{
    QVariantList list;
    list.reserve(m_bookmarks.size());
    for (const BookmarkItem& bm : m_bookmarks) {
        QVariantMap item;
        item.insert(QStringLiteral("id"), bm.id);
        item.insert(QStringLiteral("timestampMs"), bm.timestampMs);
        item.insert(QStringLiteral("formattedTime"), formatTimestampMs(bm.timestampMs));
        item.insert(QStringLiteral("label"), bm.label);
        list.append(item);
    }
    return list;
}

bool MediaEditorController::openMedia(qint64 mediaId)
{
    if (!m_db || !m_db->isOpen() || mediaId <= 0) {
        return false;
    }

    const std::optional<MediaItem> found = m_db->getById(mediaId);
    if (!found) {
        return false;
    }

    m_current = *found;
    if ((m_current.width <= 0 || m_current.height <= 0) && m_current.mediaType == QStringLiteral("screenshot")) {
        const QSize sz = QImageReader(m_current.filePath).size();
        if (sz.isValid()) {
            m_current.width = sz.width();
            m_current.height = sz.height();
        }
    }
    if (m_current.mediaType != QStringLiteral("screenshot") &&
        (m_current.width <= 0 || m_current.height <= 0 || m_current.durationMs <= 0)) {
        const Thumbnailer::VideoInfo info = Thumbnailer::probeVideo(m_current.filePath);
        if (info.width > 0 || info.durationMs > 0) {
            m_db->updateVideoInfo(m_current.id, info.durationMs, info.width, info.height);
            m_current.width = info.width > 0 ? info.width : m_current.width;
            m_current.height = info.height > 0 ? info.height : m_current.height;
            m_current.durationMs = info.durationMs > 0 ? info.durationMs : m_current.durationMs;
        }
    }
    if (m_current.width <= 0 || m_current.height <= 0) {
        m_current.width = 1920;
        m_current.height = 1080;
    }

    m_hasMedia = true;
    m_cropEnabled = false;
    m_cropX = 0.0;
    m_cropY = 0.0;
    m_cropW = 1.0;
    m_cropH = 1.0;
    m_trimStartMs = 0;
    m_trimEndMs = std::max<qint64>(0, m_current.durationMs);
    const bool playbackChanged = (m_currentPlaybackMs != 0);
    m_currentPlaybackMs = 0;

    reloadBookmarks();
    refreshNavigationContext();
    emit mediaChanged();
    emit cropChanged();
    emit trimChanged();
    if (playbackChanged) {
        emit currentPlaybackMsChanged();
    }
    return true;
}

bool MediaEditorController::openPreviousMedia()
{
    return m_prevMediaId > 0 && openMedia(m_prevMediaId);
}

bool MediaEditorController::openNextMedia()
{
    return m_nextMediaId > 0 && openMedia(m_nextMediaId);
}

void MediaEditorController::closeMedia()
{
    if (!m_hasMedia) {
        return;
    }
    m_hasMedia = false;
    m_current = {};
    m_bookmarks.clear();
    m_cropEnabled = false;
    m_cropX = 0.0;
    m_cropY = 0.0;
    m_cropW = 1.0;
    m_cropH = 1.0;
    m_trimStartMs = 0;
    m_trimEndMs = 0;
    const bool playbackChanged = (m_currentPlaybackMs != 0);
    m_currentPlaybackMs = 0;
    refreshNavigationContext();
    emit mediaChanged();
    emit bookmarksChanged();
    emit cropChanged();
    emit trimChanged();
    if (playbackChanged) {
        emit currentPlaybackMsChanged();
    }
}

void MediaEditorController::refreshNavigationContext()
{
    qint64 nextPrevId = 0;
    qint64 nextNextId = 0;
    int nextPos = 0;
    int nextTotal = 0;
    QString nextPrevTitle;
    QString nextNextTitle;

    if (m_hasMedia && m_current.id > 0) {
        const int rows = m_libraryModel ? m_libraryModel->rowCount() : 0;
        const auto rowId = [this](int row) {
            return m_libraryModel->data(m_libraryModel->index(row, 0), LibraryModel::MediaIdRole).toLongLong();
        };
        const auto rowTitle = [this](int row) {
            const QModelIndex idx = m_libraryModel->index(row, 0);
            const QString title = m_libraryModel->data(idx, LibraryModel::FileNameRole).toString();
            return title.isEmpty() ? m_libraryModel->data(idx, LibraryModel::GameNameRole).toString() : title;
        };

        int found = 0;
        while (found < rows && rowId(found) != m_current.id) {
            ++found;
        }
        if (found < rows) {
            nextTotal = rows;
            nextPos = found + 1;
            if (found > 0) {
                nextPrevId = rowId(found - 1);
                nextPrevTitle = rowTitle(found - 1);
            }
            if (found + 1 < rows) {
                nextNextId = rowId(found + 1);
                nextNextTitle = rowTitle(found + 1);
            }
        } else if (m_db && m_db->isOpen()) {
            QList<MediaItem> all = m_db->queryMedia();
            erase_if(all, [this](const MediaItem& item) { return item.mediaType != m_current.mediaType; });
            const auto it = std::find_if(all.cbegin(), all.cend(), [this](const MediaItem& item) {
                return item.id == m_current.id;
            });
            if (it != all.cend()) {
                const auto title = [](const MediaItem& item) {
                    return item.fileName.isEmpty() ? item.gameName : item.fileName;
                };
                nextTotal = all.size();
                nextPos = static_cast<int>(it - all.cbegin()) + 1;
                if (it != all.cbegin()) {
                    nextPrevId = std::prev(it)->id;
                    nextPrevTitle = title(*std::prev(it));
                }
                if (std::next(it) != all.cend()) {
                    nextNextId = std::next(it)->id;
                    nextNextTitle = title(*std::next(it));
                }
            }
        }
    }

    const bool changed = (m_prevMediaId != nextPrevId) ||
                         (m_nextMediaId != nextNextId) ||
                         (m_mediaPositionIndex != nextPos) ||
                         (m_mediaTotalCount != nextTotal) ||
                         (m_prevMediaTitle != nextPrevTitle) ||
                         (m_nextMediaTitle != nextNextTitle);
    if (!changed) {
        return;
    }

    m_prevMediaId = nextPrevId;
    m_nextMediaId = nextNextId;
    m_mediaPositionIndex = nextPos;
    m_mediaTotalCount = nextTotal;
    m_prevMediaTitle = nextPrevTitle;
    m_nextMediaTitle = nextNextTitle;
    emit navigationChanged();
}

void MediaEditorController::toggleFavorite()
{
    if (!m_hasMedia || !m_db) {
        return;
    }
    const bool nextFav = !m_current.favorite;
    if (m_db->setFavorite(m_current.id, nextFav)) {
        m_current.favorite = nextFav;
        emit mediaChanged();
        if (m_libraryModel) {
            m_libraryModel->reload();
        }
    }
}

void MediaEditorController::setTitle(const QString& title)
{
    if (!m_hasMedia || !m_db) {
        return;
    }
    const QString next = title.trimmed() == m_current.gameName ? QString() : title.trimmed();
    if (m_db->setTitle(m_current.id, next)) {
        refreshCurrent();
        if (m_libraryModel) {
            m_libraryModel->reload();
        }
    }
}

void MediaEditorController::refreshCurrent()
{
    if (!m_hasMedia || !m_db) {
        return;
    }
    if (const std::optional<MediaItem> row = m_db->getById(m_current.id)) {
        m_current.title = row->title;
        m_current.gameName = row->gameName;
        m_current.favorite = row->favorite;
        emit mediaChanged();
    }
}

void MediaEditorController::reloadBookmarks()
{
    if (!m_db || !m_hasMedia) {
        m_bookmarks.clear();
    } else {
        m_bookmarks = m_db->bookmarksForMedia(m_current.id);
    }
    emit bookmarksChanged();
}

qint64 MediaEditorController::addBookmark(qint64 timestampMs, const QString& label)
{
    if (!m_hasMedia || !m_db || !isVideo()) {
        return 0;
    }
    const qint64 clampedMs = std::max<qint64>(0, timestampMs);
    for (const BookmarkItem& bookmark : std::as_const(m_bookmarks)) {
        if (std::abs(bookmark.timestampMs - clampedMs) < 100) {
            return bookmark.id;
        }
    }
    const QString effectiveLabel = label.trimmed().isEmpty()
        ? formatTimestampMs(clampedMs)
        : label.trimmed();
    const qint64 id = m_db->addBookmark(m_current.id, clampedMs, effectiveLabel);
    if (id > 0) {
        reloadBookmarks();
    }
    return id;
}

bool MediaEditorController::removeBookmark(qint64 bookmarkId)
{
    if (!m_db || bookmarkId <= 0) {
        return false;
    }
    if (m_db->deleteBookmark(bookmarkId)) {
        reloadBookmarks();
        return true;
    }
    return false;
}

qint64 MediaEditorController::nextBookmarkMs(qint64 currentMs) const
{
    for (const BookmarkItem& bm : m_bookmarks) {
        if (bm.timestampMs > currentMs + 150) {
            return bm.timestampMs;
        }
    }
    return -1;
}

qint64 MediaEditorController::prevBookmarkMs(qint64 currentMs) const
{
    for (int i = m_bookmarks.size() - 1; i >= 0; --i) {
        if (m_bookmarks.at(i).timestampMs < currentMs - 300) {
            return m_bookmarks.at(i).timestampMs;
        }
    }
    return -1;
}

void MediaEditorController::setCropNormalized(qreal x, qreal y, qreal w, qreal h)
{
    const qreal clampedX = std::clamp(x, qreal(0.0), qreal(1.0) - kMinNormalizedCrop);
    const qreal clampedY = std::clamp(y, qreal(0.0), qreal(1.0) - kMinNormalizedCrop);
    const qreal clampedW = std::clamp(w, kMinNormalizedCrop, qreal(1.0) - clampedX);
    const qreal clampedH = std::clamp(h, kMinNormalizedCrop, qreal(1.0) - clampedY);

    m_cropX = clampedX;
    m_cropY = clampedY;
    m_cropW = clampedW;
    m_cropH = clampedH;
    m_cropEnabled = (m_cropX > 0.001 || m_cropY > 0.001 || m_cropW < 0.999 || m_cropH < 0.999);
    emit cropChanged();
}

void MediaEditorController::resetCrop()
{
    m_cropEnabled = false;
    m_cropX = 0.0;
    m_cropY = 0.0;
    m_cropW = 1.0;
    m_cropH = 1.0;
    emit cropChanged();
}

void MediaEditorController::applyAspectCrop(qreal aspectRatio)
{
    if (!m_hasMedia || m_current.width <= 0 || m_current.height <= 0) {
        return;
    }
    if (aspectRatio <= 0.0) {
        resetCrop();
        return;
    }

    const qreal srcAspect = static_cast<qreal>(m_current.width) / static_cast<qreal>(m_current.height);
    qreal w = 1.0;
    qreal h = 1.0;
    if (srcAspect > aspectRatio) {
        w = aspectRatio / srcAspect;
    } else {
        h = srcAspect / aspectRatio;
    }
    const qreal x = (1.0 - w) * 0.5;
    const qreal y = (1.0 - h) * 0.5;
    setCropNormalized(x, y, w, h);
}

void MediaEditorController::syncDurationMs(qint64 durationMs)
{
    if (!m_hasMedia || !isVideo() || durationMs <= 0) {
        return;
    }
    const qint64 prevDuration = m_current.durationMs;
    if (std::abs(prevDuration - durationMs) < 50) {
        return;
    }
    m_current.durationMs = durationMs;
    if (m_trimEndMs <= 0 || std::abs(m_trimEndMs - prevDuration) <= 100) {
        m_trimEndMs = durationMs;
    } else {
        m_trimEndMs = std::clamp(m_trimEndMs, m_trimStartMs + 200, durationMs);
    }
    m_trimStartMs = std::clamp(m_trimStartMs, qint64(0), std::max<qint64>(0, m_trimEndMs - 200));
    emit mediaChanged();
    emit trimChanged();
}

void MediaEditorController::setTrimStartMs(qint64 ms)
{
    if (!isVideo()) {
        return;
    }
    const qint64 endMs = trimEndMs();
    const qint64 maxStart = (endMs > 200) ? (endMs - 200) : 0;
    const qint64 clamped = std::clamp(ms, qint64(0), maxStart);
    if (m_trimStartMs == clamped) {
        return;
    }
    m_trimStartMs = clamped;
    emit trimChanged();
}

void MediaEditorController::setTrimEndMs(qint64 ms)
{
    if (!isVideo()) {
        return;
    }
    const qint64 durMs = (m_current.durationMs > 0) ? m_current.durationMs : std::max<qint64>(ms, m_trimStartMs + 200);
    const qint64 minEnd = std::min(durMs, m_trimStartMs + 200);
    const qint64 clamped = std::clamp(ms, minEnd, durMs);
    if (m_trimEndMs == clamped) {
        return;
    }
    m_trimEndMs = clamped;
    emit trimChanged();
}

void MediaEditorController::setTrimRangeMs(qint64 startMs, qint64 endMs)
{
    if (!isVideo()) {
        return;
    }
    const qint64 durMs = (m_current.durationMs > 0)
        ? m_current.durationMs
        : std::max<qint64>(endMs, startMs + 200);
    if (durMs <= 0) {
        return;
    }

    const qint64 span = std::clamp(endMs - startMs, qint64(200), durMs);
    const qint64 maxStart = std::max<qint64>(0, durMs - span);
    const qint64 newStart = std::clamp(startMs, qint64(0), maxStart);
    const qint64 newEnd = newStart + span;
    if (m_trimStartMs == newStart && m_trimEndMs == newEnd) {
        return;
    }

    m_trimStartMs = newStart;
    m_trimEndMs = newEnd;
    emit trimChanged();
}

void MediaEditorController::resetTrim()
{
    if (!m_hasMedia) {
        return;
    }
    m_trimStartMs = 0;
    m_trimEndMs = std::max<qint64>(0, m_current.durationMs);
    emit trimChanged();
}

QString MediaEditorController::saveEditedScreenshot(
    int targetWidth,
    int targetHeight,
    bool overwriteOriginal)
{
    if (!m_hasMedia || !isScreenshot()) {
        return {};
    }

    QImage src;
    {
        QImageReader reader(m_current.filePath);
        reader.setAutoTransform(true);
        src = reader.read();
    }
    if (src.isNull()) {
        return {};
    }

    const QRect srcBounds(0, 0, src.width(), src.height());
    QRect cropRect = cropPixelRect().intersected(srcBounds);
    if (cropRect.isEmpty()) {
        cropRect = srcBounds;
    }

    QImage edited = src.copy(cropRect);
    if (targetWidth > 0 && targetHeight > 0 &&
        (targetWidth != edited.width() || targetHeight != edited.height())) {
        edited = edited.scaled(targetWidth, targetHeight, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    return storeScreenshot(edited, overwriteOriginal, QStringLiteral("edited"));
}

QString MediaEditorController::saveMarkup(const QVariantList& strokes)
{
    if (!m_hasMedia || !isScreenshot() || strokes.isEmpty()) {
        return {};
    }
    QImageReader reader(m_current.filePath);
    reader.setAutoTransform(true);
    QImage image = reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) {
        return {};
    }

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal penWidth = std::max(2.0, image.width() * 0.0035);
    for (const QVariant& entry : strokes) {
        const QVariantMap stroke = entry.toMap();
        QPolygonF points;
        for (const QVariant& value : stroke.value(QStringLiteral("points")).toList()) {
            const QVariantMap point = value.toMap();
            points.append(QPointF(point.value(QStringLiteral("x")).toReal() * image.width(),
                                  point.value(QStringLiteral("y")).toReal() * image.height()));
        }
        if (points.size() < 2) {
            continue;
        }
        painter.setPen(QPen(QColor(stroke.value(QStringLiteral("color")).toString()), penWidth,
                            Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const QString tool = stroke.value(QStringLiteral("tool")).toString();
        if (tool == QStringLiteral("box")) {
            painter.drawRect(QRectF(points.first(), points.last()).normalized());
        } else if (tool == QStringLiteral("arrow")) {
            const QPointF tip = points.last();
            const qreal angle = std::atan2(tip.y() - points.first().y(), tip.x() - points.first().x());
            const qreal head = penWidth * 5.0;
            painter.drawLine(points.first(), tip);
            for (const qreal turn : {-0.5, 0.5}) {
                painter.drawLine(tip, tip - QPointF(head * std::cos(angle + turn), head * std::sin(angle + turn)));
            }
        } else {
            painter.drawPolyline(points);
        }
    }
    painter.end();
    return storeScreenshot(image, false, QStringLiteral("mark"));
}

QString MediaEditorController::storeScreenshot(const QImage& edited, bool overwriteOriginal, const QString& suffix)
{
    const QString fmtSetting = m_config ? m_config->screenshotFormat() : QStringLiteral("png");
    const int quality = m_config ? m_config->screenshotQuality() : 92;
    const auto [qtFmt, ext] = ScreenshotService::resolveFormatAndExtension(
        overwriteOriginal ? QFileInfo(m_current.filePath).suffix() : fmtSetting);

    QString outPath;
    if (overwriteOriginal) {
        outPath = m_current.filePath;
    } else {
        const QFileInfo fi(m_current.filePath);
        const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("HHmmss"));
        QDir destDir = m_config
            ? QDir(QDir(m_config->outputDirectory()).filePath(QStringLiteral("Screenshots")))
            : fi.absoluteDir();
        destDir.mkpath(QStringLiteral("."));
        const QString base = QStringLiteral("%1_%2_%3").arg(fi.completeBaseName(), suffix, stamp);
        outPath = destDir.filePath(base + QLatin1Char('.') + ext);
        for (int n = 2; QFileInfo::exists(outPath); ++n) {
            outPath = destDir.filePath(QStringLiteral("%1_%2.%3").arg(base).arg(n).arg(ext));
        }
    }

    const QByteArray fmtBytes = qtFmt.toLatin1();
    const int qtQuality = (ext == QStringLiteral("png")) ? -1 : quality;
    QSaveFile out(outPath);
    if (!out.open(QIODevice::WriteOnly) || !edited.save(&out, fmtBytes.constData(), qtQuality) || !out.commit()) {
        return {};
    }

    if (m_config && m_config->screenshotAutoCopy()) {
        if (QClipboard* clipboard = QGuiApplication::clipboard()) {
            clipboard->setImage(edited);
        }
    }

    const QFileInfo savedInfo(outPath);
    if (m_db && m_db->isOpen()) {
        MediaItem updated = m_current;
        if (!overwriteOriginal) {
            updated.id = 0;
            updated.favorite = false;
            updated.thumbnailPath.clear();
        }
        updated.filePath = savedInfo.absoluteFilePath();
        updated.fileName = savedInfo.fileName();
        updated.width = edited.width();
        updated.height = edited.height();
        updated.fileSizeBytes = savedInfo.size();
        if (!overwriteOriginal) {
            updated.createdAtMs = QDateTime::currentMSecsSinceEpoch();
        }

        const qint64 savedId = m_db->upsertMedia(updated);
        if (savedId > 0 && m_thumbnailer) {
            if (overwriteOriginal) {
                m_thumbnailer->discard(savedId);
            }
            m_thumbnailer->requestThumbnail(savedId, updated.filePath, QStringLiteral("screenshot"));
        }
        if (overwriteOriginal) {
            m_current.width = edited.width();
            m_current.height = edited.height();
            m_current.fileSizeBytes = savedInfo.size();
            resetCrop();
            emit mediaChanged();
        }
    }

    if (m_libraryModel) {
        m_libraryModel->reload();
    }
    emit screenshotEditedSaved(savedInfo.absoluteFilePath());
    return savedInfo.absoluteFilePath();
}

QString MediaEditorController::formatTimestampMs(qint64 ms)
{
    if (ms < 0) {
        ms = 0;
    }
    const qint64 totalSec = ms / 1000;
    const qint64 tenths = (ms % 1000) / 100;
    const qint64 mins = totalSec / 60;
    const qint64 secs = totalSec % 60;
    return QStringLiteral("%1:%2.%3")
        .arg(mins, 2, 10, QLatin1Char('0'))
        .arg(secs, 2, 10, QLatin1Char('0'))
        .arg(tenths);
}

}
