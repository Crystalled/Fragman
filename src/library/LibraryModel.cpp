#include "library/LibraryModel.h"

#include "library/FileTrash.h"
#include "library/MediaText.h"
#include "library/Thumbnailer.h"

#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <utility>

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#endif

namespace fragman {

namespace {

constexpr int kMaxIncrementalChanges = 64;
// Thumbnails arrive one by one, the lists take them in batches.
constexpr int kLeavingRetryMs = 200;
constexpr int kLeavingAttempts = 10;
constexpr int kBackgroundRevisionMs = 50;

bool sameShape(const MediaItem& a, const MediaItem& b)
{
    return a.width == b.width && a.height == b.height && a.gameName == b.gameName && a.createdAtMs == b.createdAtMs &&
        a.fileSizeBytes == b.fileSizeBytes;
}

bool sameContent(const MediaItem& a, const MediaItem& b)
{
    return a.filePath == b.filePath && a.fileName == b.fileName && a.mediaType == b.mediaType &&
        a.gameName == b.gameName && a.windowTitle == b.windowTitle && a.thumbnailPath == b.thumbnailPath &&
        a.createdAtMs == b.createdAtMs && a.durationMs == b.durationMs && a.fileSizeBytes == b.fileSizeBytes &&
        a.width == b.width && a.height == b.height && a.favorite == b.favorite && a.tags == b.tags && a.title == b.title;
}

bool isTrimmed(const MediaItem& item)
{
    return item.mediaType != QStringLiteral("screenshot") && item.filePath.contains(QStringLiteral("/Exports/"));
}

}

LibraryModel::~LibraryModel()
{
    for (const Leaving& entry : std::as_const(m_leaving)) {
        if (const auto item = m_db && m_db->isOpen() ? m_db->getById(entry.mediaId) : std::nullopt) {
            removeItem(*item, true, entry.forGood);
        }
    }
}

LibraryModel::LibraryModel(Database* db, Thumbnailer* thumbnailer, QObject* parent)
    : QAbstractListModel(parent)
    , m_db(db)
    , m_thumbnailer(thumbnailer)
{
    for (const auto signal : {&LibraryModel::rowsInserted, &LibraryModel::rowsRemoved}) {
        connect(this, signal, this, &LibraryModel::scheduleLayoutRevision);
    }
    connect(this, &LibraryModel::modelReset, this, &LibraryModel::scheduleLayoutRevision);
    m_revisionTimer.setSingleShot(true);
    m_revisionTimer.setInterval(kBackgroundRevisionMs);
    connect(&m_revisionTimer, &QTimer::timeout, this, &LibraryModel::scheduleRevision);
    connect(this, &LibraryModel::dataChanged, this,
            [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
                if (roles.contains(ThumbnailUrlRole) || roles.contains(DurationMsRole)) {
                    if (!m_revisionTimer.isActive()) {
                        m_revisionTimer.start();
                    }
                } else {
                    scheduleRevision();
                }
            });
    m_leavingTimer.setInterval(kLeavingRetryMs);
    connect(&m_leavingTimer, &QTimer::timeout, this, &LibraryModel::removeLeaving);
    if (m_thumbnailer) {
        connect(m_thumbnailer, &Thumbnailer::videoInfoReady, this, &LibraryModel::onVideoInfoReady);
        connect(m_thumbnailer, &Thumbnailer::thumbnailReady, this, &LibraryModel::onThumbnailReady);
    }
}

int LibraryModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

QHash<int, QByteArray> LibraryModel::roleNames() const
{
    return {
        {MediaIdRole, "mediaId"},
        {FilePathRole, "filePath"},
        {FileNameRole, "fileName"},
        {MediaTypeRole, "mediaType"},
        {GameNameRole, "gameName"},
        {WindowTitleRole, "windowTitle"},
        {ThumbnailUrlRole, "thumbnailUrl"},
        {CreatedAtMsRole, "createdAtMs"},
        {FormattedDateRole, "formattedDate"},
        {DurationMsRole, "durationMs"},
        {FormattedDurationRole, "formattedDuration"},
        {FileSizeBytesRole, "fileSizeBytes"},
        {FormattedSizeRole, "formattedSize"},
        {WidthRole, "width"},
        {HeightRole, "height"},
        {ResolutionTextRole, "resolutionText"},
        {FavoriteRole, "favorite"},
        {SelectedRole, "selected"},
        {TitleRole, "title"},
        {SubtitleRole, "subtitle"},
    };
}

QVariant LibraryModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size()) {
        return {};
    }

    const MediaItem& item = m_items.at(index.row());
    switch (role) {
    case MediaIdRole:
        return item.id;
    case FilePathRole:
        return item.filePath;
    case FileNameRole:
        return item.fileName;
    case MediaTypeRole:
        return item.mediaType;
    case GameNameRole:
        return item.gameName.isEmpty() ? QStringLiteral("Desktop") : item.gameName;
    case WindowTitleRole:
        return item.windowTitle;
    case ThumbnailUrlRole:
        return item.thumbnailPath.isEmpty()
            ? QString()
            : QUrl::fromLocalFile(item.thumbnailPath).toString();
    case CreatedAtMsRole:
        return item.createdAtMs;
    case FormattedDateRole:
        return formatTimestamp(item.createdAtMs);
    case DurationMsRole:
        return item.durationMs;
    case FormattedDurationRole:
        return formatDuration(item.durationMs);
    case FileSizeBytesRole:
        return item.fileSizeBytes;
    case FormattedSizeRole:
        return formatBytes(item.fileSizeBytes);
    case WidthRole:
        return item.width;
    case HeightRole:
        return item.height;
    case ResolutionTextRole:
        if (item.width > 0 && item.height > 0) {
            return QStringLiteral("%1x%2").arg(item.width).arg(item.height);
        }
        return QString();
    case FavoriteRole:
        return item.favorite;
    case TitleRole:
        return media_text::title(item);
    case SubtitleRole:
        return media_text::subtitle(item);
    case SelectedRole:
        return m_selectedIds.contains(item.id);
    default:
        return {};
    }
}

void LibraryModel::follow(LibraryModel* source)
{
    m_leader = source;
    connect(source, &LibraryModel::contentChanged, this, &LibraryModel::reload);
}

void LibraryModel::refreshTexts()
{
    if (!m_items.isEmpty()) {
        emit dataChanged(index(0), index(m_items.size() - 1), {TitleRole, SubtitleRole});
    }
}

int LibraryModel::rowOf(qint64 mediaId) const
{
    const auto it = std::find_if(m_items.cbegin(), m_items.cend(), [mediaId](const MediaItem& item) {
        return item.id == mediaId;
    });
    return it == m_items.cend() ? -1 : static_cast<int>(it - m_items.cbegin());
}

qint64 LibraryModel::idAt(int row) const
{
    return row >= 0 && row < m_items.size() ? m_items.at(row).id : 0;
}

QString LibraryModel::thumbnailAt(int row) const
{
    return data(index(row), ThumbnailUrlRole).toString();
}

double LibraryModel::recentBytesPerSecond() const
{
    return m_recentBytesPerSecond;
}

QVariantMap LibraryModel::itemAt(int row) const
{
    if (row < 0 || row >= m_items.size()) {
        return {};
    }
    const MediaItem& item = m_items.at(row);
    const QModelIndex idx = index(row);
    const bool screenshot = item.mediaType == QStringLiteral("screenshot");
    QStringList details{media_text::subtitle(item)};
    if (!screenshot) {
        details.append(formatBytes(item.fileSizeBytes));
    } else if (item.width > 0 && item.height > 0) {
        details.append(QStringLiteral("%1×%2").arg(item.width).arg(item.height));
    }
    if (item.deletedAtMs > 0) {
        constexpr qint64 kDayMs = 24LL * 60 * 60 * 1000;
        const qint64 passed = std::max<qint64>(0, QDateTime::currentMSecsSinceEpoch() - item.deletedAtMs) / kDayMs;
        const qint64 left = std::max<qint64>(1, kTrashDays - passed);
        details = {left == 1 ? tr("1 gün kaldı") : tr("%1 gün kaldı").arg(left), formatBytes(item.fileSizeBytes)};
    }
    details.removeAll(QString());
    return {
        {QStringLiteral("trashed"), item.deletedAtMs > 0},
        {QStringLiteral("mediaId"), item.id},
        {QStringLiteral("filePath"), item.filePath},
        {QStringLiteral("mediaType"), item.mediaType},
        {QStringLiteral("thumbnailUrl"), data(idx, ThumbnailUrlRole)},
        {QStringLiteral("title"), media_text::title(item)},
        {QStringLiteral("details"), details.join(QStringLiteral(" · "))},
        {QStringLiteral("duration"), formatDuration(item.durationMs)},
        {QStringLiteral("width"), item.width},
        {QStringLiteral("height"), item.height},
        {QStringLiteral("durationMs"), item.durationMs},
        {QStringLiteral("size"), formatBytes(item.fileSizeBytes)},
        {QStringLiteral("favorite"), item.favorite},
        {QStringLiteral("selected"), m_selectedIds.contains(item.id)},
    };
}

QList<qreal> LibraryModel::aspectRatios() const
{
    QList<qreal> ratios;
    ratios.reserve(m_items.size());
    for (const MediaItem& item : m_items) {
        ratios.append(item.width > 0 && item.height > 0 ? static_cast<qreal>(item.width) / item.height : 16.0 / 9.0);
    }
    return ratios;
}

QVariantList LibraryModel::sessions(int limit) const
{
    constexpr qint64 kLongestBreakMs = 90 * 60 * 1000;
    QList<const MediaItem*> clips;
    for (const MediaItem& item : m_items) {
        if (item.mediaType != QStringLiteral("screenshot") && item.createdAtMs > 0 && !isTrimmed(item)) {
            clips.append(&item);
        }
    }
    std::stable_sort(clips.begin(), clips.end(), [](const MediaItem* a, const MediaItem* b) {
        return a->createdAtMs > b->createdAtMs;
    });

    QVariantList result;
    for (qsizetype first = 0; first < clips.size() && result.size() < limit;) {
        QVariantList ids;
        QHash<QString, int> games;
        qint64 bytes = 0;
        qsizetype end = first;
        while (end < clips.size() &&
               (end == first || clips.at(end - 1)->createdAtMs - clips.at(end)->createdAtMs <= kLongestBreakMs)) {
            const MediaItem& clip = *clips.at(end);
            ids.append(clip.id);
            bytes += clip.fileSizeBytes;
            if (const QString game = media_text::source(clip); !game.isEmpty()) {
                ++games[game];
            }
            ++end;
        }
        QString game;
        for (auto it = games.cbegin(); it != games.cend(); ++it) {
            if (game.isEmpty() || it.value() > games.value(game) || (it.value() == games.value(game) && it.key() < game)) {
                game = it.key();
            }
        }
        const auto clock = [](qint64 epochMs) {
            return QDateTime::fromMSecsSinceEpoch(epochMs).toString(QStringLiteral("HH:mm"));
        };
        const QString from = clock(clips.at(end - 1)->createdAtMs);
        const QString to = clock(clips.at(first)->createdAtMs);
        result.append(QVariantMap{
            {QStringLiteral("day"), media_text::dayLabel(clips.at(end - 1)->createdAtMs)},
            {QStringLiteral("time"), from == to ? from : from + QStringLiteral("–") + to},
            {QStringLiteral("game"), game},
            {QStringLiteral("size"), formatBytes(bytes)},
            {QStringLiteral("clips"), ids},
        });
        first = end;
    }
    return result;
}

QList<qint64> LibraryModel::latestScreenshots(int limit) const
{
    QList<const MediaItem*> shots;
    for (const MediaItem& item : m_items) {
        if (item.mediaType == QStringLiteral("screenshot")) {
            shots.append(&item);
        }
    }
    std::stable_sort(shots.begin(), shots.end(), [](const MediaItem* a, const MediaItem* b) {
        return a->createdAtMs > b->createdAtMs;
    });
    QList<qint64> ids;
    for (const MediaItem* shot : shots) {
        if (ids.size() >= limit) {
            break;
        }
        ids.append(shot->id);
    }
    return ids;
}

int LibraryModel::revision() const
{
    return m_revision;
}

void LibraryModel::scheduleRevision()
{
    if (m_revisionPending) {
        return;
    }
    m_revisionPending = true;
    QMetaObject::invokeMethod(this, [this]() {
        m_revisionPending = false;
        ++m_revision;
        emit revised();
    }, Qt::QueuedConnection);
}

void LibraryModel::scheduleLayoutRevision()
{
    scheduleRevision();
    if (m_layoutPending) {
        return;
    }
    m_layoutPending = true;
    QMetaObject::invokeMethod(this, [this]() {
        m_layoutPending = false;
        ++m_layoutRevision;
        emit layoutRevised();
    }, Qt::QueuedConnection);
}

int LibraryModel::count() const
{
    return m_items.size();
}

int LibraryModel::totalCount() const
{
    return m_totalCount;
}

QString LibraryModel::formattedTotalSize() const
{
    return formatBytes(m_totalSizeBytes);
}

QString LibraryModel::section() const
{
    return m_section;
}

QString LibraryModel::source() const
{
    return m_source;
}

QString LibraryModel::searchQuery() const
{
    return m_searchQuery;
}

QString LibraryModel::sortOrder() const
{
    return m_sortOrder;
}

QVariantMap LibraryModel::sectionCounts() const
{
    return m_sectionCounts;
}

QVariantList LibraryModel::sources() const
{
    return m_sources;
}

QString LibraryModel::formattedScopeSize() const
{
    return formatBytes(m_scopeSizeBytes);
}

QVariantList LibraryModel::selectedItems() const
{
    QList<MediaItem> chosen;
    for (const MediaItem& item : m_items) {
        if (m_selectedIds.contains(item.id)) {
            chosen.append(item);
        }
    }
    std::sort(chosen.begin(), chosen.end(), [](const MediaItem& a, const MediaItem& b) { return a.createdAtMs < b.createdAtMs; });
    QVariantList list;
    for (const MediaItem& item : std::as_const(chosen)) {
        list.append(QVariantMap{
            {QStringLiteral("mediaId"), item.id},
            {QStringLiteral("title"), media_text::title(item)},
            {QStringLiteral("thumbnailUrl"), item.thumbnailPath.isEmpty() ? QString() : QUrl::fromLocalFile(item.thumbnailPath).toString()},
            {QStringLiteral("durationMs"), item.durationMs},
            {QStringLiteral("duration"), formatDuration(item.durationMs)},
        });
    }
    return list;
}

QVariantList LibraryModel::dragIds(qint64 mediaId) const
{
    QVariantList ids;
    if (m_selectedIds.contains(mediaId)) {
        for (const QVariant& item : selectedItems()) {
            ids.append(item.toMap().value(QStringLiteral("mediaId")));
        }
    }
    return ids.isEmpty() ? QVariantList{mediaId} : ids;
}

int LibraryModel::selectedCount() const
{
    return m_selectedIds.size();
}

bool LibraryModel::hasSelection() const
{
    return !m_selectedIds.isEmpty();
}

void LibraryModel::setTypeFilter(const QString& filter)
{
    const QString next = filter.isEmpty() ? QStringLiteral("all") : filter;
    if (m_typeFilter == next) {
        return;
    }
    m_typeFilter = next;
    emit filterChanged();
    reloadItems(true);
}

void LibraryModel::setSection(const QString& section)
{
    if (m_section == section) {
        return;
    }
    m_section = section;
    emit filterChanged();
    reloadItems(true);
}

void LibraryModel::setSource(const QString& source)
{
    if (m_source == source) {
        return;
    }
    m_source = source;
    emit filterChanged();
    reloadItems(true);
}

void LibraryModel::setSearchQuery(const QString& query)
{
    if (m_searchQuery == query) {
        return;
    }
    m_searchQuery = query;
    emit filterChanged();
    reloadItems(true);
}

void LibraryModel::setSortOrder(const QString& order)
{
    const QString next = order.isEmpty() ? QStringLiteral("date_desc") : order;
    if (m_sortOrder == next) {
        return;
    }
    m_sortOrder = next;
    emit filterChanged();
    reloadItems(true);
}

void LibraryModel::reload()
{
    reloadItems(false);
    emit contentChanged();
}

void LibraryModel::applyItems(QList<MediaItem> next, bool forceReset)
{
    const auto reset = [&]() {
        beginResetModel();
        m_items = std::move(next);
        endResetModel();
    };
    if (forceReset || m_items.isEmpty() || next.isEmpty()) {
        if (!m_items.isEmpty() || !next.isEmpty()) {
            reset();
        }
        return;
    }

    QSet<qint64> oldIds;
    QSet<qint64> nextIds;
    for (const MediaItem& item : std::as_const(m_items)) {
        oldIds.insert(item.id);
    }
    for (const MediaItem& item : std::as_const(next)) {
        nextIds.insert(item.id);
    }
    QList<qint64> keptOld;
    QList<qint64> keptNext;
    for (const MediaItem& item : std::as_const(m_items)) {
        if (nextIds.contains(item.id)) {
            keptOld.append(item.id);
        }
    }
    for (const MediaItem& item : std::as_const(next)) {
        if (oldIds.contains(item.id)) {
            keptNext.append(item.id);
        }
    }
    const qsizetype changes = (m_items.size() - keptOld.size()) + (next.size() - keptNext.size());
    if (keptOld != keptNext || keptOld.isEmpty() || changes > kMaxIncrementalChanges) {
        reset();
        return;
    }

    for (int row = m_items.size() - 1; row >= 0; --row) {
        if (!nextIds.contains(m_items.at(row).id)) {
            beginRemoveRows({}, row, row);
            m_items.removeAt(row);
            endRemoveRows();
        }
    }
    for (int row = 0; row < next.size(); ++row) {
        if (row >= m_items.size() || m_items.at(row).id != next.at(row).id) {
            beginInsertRows({}, row, row);
            m_items.insert(row, next.at(row));
            endInsertRows();
        } else if (!sameContent(m_items.at(row), next.at(row))) {
            const bool reshaped = !sameShape(m_items.at(row), next.at(row));
            m_items[row] = next.at(row);
            if (reshaped) {
                scheduleLayoutRevision();
            }
            emit dataChanged(index(row), index(row));
        }
    }
}

bool LibraryModel::passesFilters(const MediaItem& item) const
{
    return (m_section != QStringLiteral("favorites") || item.favorite) &&
        (m_section != QStringLiteral("trimmed") || isTrimmed(item)) &&
        (m_source == kAnySource || media_text::source(item) == m_source) &&
        media_text::matches(item, m_searchQuery);
}

bool LibraryModel::showsTrash() const
{
    return m_section == QStringLiteral("trash");
}

void LibraryModel::updateScope(const QList<MediaItem>& live, const QList<MediaItem>& trashed)
{
    constexpr int kRateSamples = 5;
    int favorites = 0;
    int trimmed = 0;
    qint64 sizeBytes = 0;
    QHash<QString, int> perSource;
    QList<const MediaItem*> measured;
    for (const MediaItem& item : showsTrash() ? trashed : live) {
        sizeBytes += item.fileSizeBytes;
        ++perSource[media_text::source(item)];
    }
    for (const MediaItem& item : live) {
        favorites += item.favorite ? 1 : 0;
        trimmed += isTrimmed(item) ? 1 : 0;
        if (item.durationMs > 0 && item.fileSizeBytes > 0 && !isTrimmed(item)) {
            measured.append(&item);
        }
    }

    std::sort(measured.begin(), measured.end(), [](const MediaItem* a, const MediaItem* b) {
        return a->createdAtMs > b->createdAtMs;
    });
    double bytes = 0.0;
    double seconds = 0.0;
    for (qsizetype i = 0; i < std::min<qsizetype>(kRateSamples, measured.size()); ++i) {
        bytes += static_cast<double>(measured.at(i)->fileSizeBytes);
        seconds += static_cast<double>(measured.at(i)->durationMs) / 1000.0;
    }
    m_recentBytesPerSecond = seconds > 0.0 ? bytes / seconds : 0.0;

    QStringList names = perSource.keys();
    std::sort(names.begin(), names.end(), [&perSource](const QString& a, const QString& b) {
        if (a.isEmpty() != b.isEmpty()) {
            return b.isEmpty();
        }
        const int left = perSource.value(a);
        const int right = perSource.value(b);
        return left != right ? left > right : a.localeAwareCompare(b) < 0;
    });
    QVariantList sources;
    for (const QString& name : std::as_const(names)) {
        sources.append(QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("count"), perSource.value(name)}});
    }
    const QVariantMap counts{
        {QStringLiteral("all"), static_cast<int>(live.size())},
        {QStringLiteral("trash"), static_cast<int>(trashed.size())},
        {QStringLiteral("favorites"), favorites},
        {QStringLiteral("trimmed"), trimmed},
    };
    if (m_source != kAnySource && !perSource.contains(m_source)) {
        m_source = kAnySource;
        emit filterChanged();
    }
    if (m_sectionCounts != counts || m_sources != sources || m_scopeSizeBytes != sizeBytes) {
        m_sectionCounts = counts;
        m_sources = sources;
        m_scopeSizeBytes = sizeBytes;
        emit scopeChanged();
    }
}

void LibraryModel::reloadEverywhere()
{
    (m_leader ? m_leader : this)->reload();
}

void LibraryModel::reloadItems(bool forceReset)
{
    if (!m_db || !m_db->isOpen()) {
        return;
    }

    MediaQuery query;
    query.typeFilter = m_typeFilter;
    query.sortOrder = m_sortOrder;

    QList<MediaItem> nextItems = m_db->queryMedia(query);
    query.trashed = true;
    QList<MediaItem> trashedItems = m_db->queryMedia(query);
    updateScope(nextItems, trashedItems);
    if (showsTrash()) {
        nextItems = std::move(trashedItems);
    }
    nextItems.removeIf([this](const MediaItem& item) { return !passesFilters(item); });
    QSet<qint64> visibleIds;
    visibleIds.reserve(nextItems.size());
    for (MediaItem& item : nextItems) {
        visibleIds.insert(item.id);
        if (item.thumbnailPath.isEmpty() || m_seenThumbnails.contains(item.thumbnailPath)) {
            continue;
        }
        if (QFileInfo::exists(item.thumbnailPath)) {
            m_seenThumbnails.insert(item.thumbnailPath);
        } else {
            item.thumbnailPath.clear();
        }
    }

    const int prevSel = m_selectedIds.size();
    m_selectedIds.intersect(visibleIds);

    applyItems(std::move(nextItems), forceReset);
    if (m_leader) {
        emit countChanged();
        if (m_selectedIds.size() != prevSel) {
            emit selectionChanged();
        }
        return;
    }

    const Database::LibraryStats stats = m_db->libraryStats();
    const bool statsDiffer = m_totalCount != stats.count ||
        m_totalSizeBytes != stats.totalSizeBytes;
    m_totalCount = stats.count;
    m_totalSizeBytes = stats.totalSizeBytes;

    emit countChanged();
    if (statsDiffer) {
        emit statsChanged();
    }
    if (m_selectedIds.size() != prevSel) {
        emit selectionChanged();
    }

    if (m_thumbnailer) {
        if (!m_orphansChecked) {
            m_orphansChecked = true;
            m_thumbnailer->removeOrphans(m_db->allMediaIds());
        }
        m_thumbnailer->beginBatch();
        for (const MediaItem& item : std::as_const(m_items)) {
            if (item.thumbnailPath.isEmpty()) {
                m_thumbnailer->requestThumbnail(item.id, item.filePath, item.mediaType);
            }
            if (item.durationMs <= 0 || item.width <= 0) {
                m_thumbnailer->requestVideoInfo(item.id, item.filePath);
            }
        }
    }
}

void LibraryModel::onVideoInfoReady(qint64 mediaId, qint64 durationMs, int width, int height)
{
    // The lists that follow this one hear of it as well.
    if (!m_leader && m_db && m_db->isOpen()) {
        m_db->updateVideoInfo(mediaId, durationMs, width, height);
    }
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).id == mediaId) {
            MediaItem& item = m_items[i];
            const MediaItem before = item;
            item.durationMs = durationMs > 0 ? durationMs : item.durationMs;
            item.width = width > 0 ? width : item.width;
            item.height = height > 0 ? height : item.height;
            if (!sameShape(before, item)) {
                scheduleLayoutRevision();
            }
            const QModelIndex idx = index(i);
            emit dataChanged(idx, idx,
                {DurationMsRole, FormattedDurationRole, WidthRole, HeightRole, ResolutionTextRole});
            break;
        }
    }
}

void LibraryModel::onThumbnailReady(qint64 mediaId, const QString& thumbnailPath)
{
    if (!m_leader && m_db && m_db->isOpen()) {
        m_db->updateThumbnailPath(mediaId, thumbnailPath);
    }

    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).id == mediaId) {
            m_items[i].thumbnailPath = thumbnailPath;
            const QModelIndex idx = index(i);
            emit dataChanged(idx, idx, {ThumbnailUrlRole});
            break;
        }
    }
}

void LibraryModel::toggleFavorite(qint64 mediaId)
{
    if (!m_db || !m_db->isOpen()) {
        return;
    }
    const std::optional<MediaItem> item = m_db->getById(mediaId);
    if (item && m_db->setFavorite(mediaId, !item->favorite)) {
        reloadEverywhere();
    }
}

void LibraryModel::setGame(const QVariantList& mediaIds, const QString& gameName)
{
    QList<qint64> ids;
    for (const QVariant& id : mediaIds) {
        ids.append(id.toLongLong());
    }
    if (m_db && m_db->isOpen() && m_db->setGame(ids, gameName) > 0) {
        reloadEverywhere();
    }
}

void LibraryModel::toggleSelection(qint64 mediaId)
{
    if (m_selectedIds.contains(mediaId)) {
        m_selectedIds.remove(mediaId);
    } else {
        m_selectedIds.insert(mediaId);
    }
    emit selectionChanged();

    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).id == mediaId) {
            const QModelIndex idx = index(i);
            emit dataChanged(idx, idx, {SelectedRole});
            break;
        }
    }
}

void LibraryModel::selectAll()
{
    if (m_items.isEmpty()) {
        return;
    }
    for (const MediaItem& item : m_items) {
        m_selectedIds.insert(item.id);
    }
    emit selectionChanged();
    emit dataChanged(index(0), index(m_items.size() - 1), {SelectedRole});
}

void LibraryModel::clearSelection()
{
    if (m_selectedIds.isEmpty()) {
        return;
    }
    m_selectedIds.clear();
    emit selectionChanged();
    if (!m_items.isEmpty()) {
        emit dataChanged(index(0), index(m_items.size() - 1), {SelectedRole});
    }
}

bool LibraryModel::isSelected(qint64 mediaId) const
{
    return m_selectedIds.contains(mediaId);
}

bool LibraryModel::removeItem(const MediaItem& item, bool removeMediaFile, bool forGood)
{
    if (removeMediaFile && !forGood && item.deletedAtMs == 0 && QFileInfo::exists(item.filePath)) {
        const QString path = file_trash::moveIn(item.filePath);
        if (path.isEmpty()) {
            qWarning("LibraryModel: could not delete %s", qUtf8Printable(item.filePath));
            return false;
        }
        return m_db->setTrashed(item.id, path, QDateTime::currentMSecsSinceEpoch());
    }
    if (removeMediaFile && !file_trash::erase(item.filePath)) {
        qWarning("LibraryModel: could not erase %s", qUtf8Printable(item.filePath));
        return false;
    }
    if (m_thumbnailer) {
        m_thumbnailer->discard(item.id);
    }
    m_seenThumbnails.remove(item.thumbnailPath);
    if (!item.thumbnailPath.isEmpty()) {
        QFile::remove(item.thumbnailPath);
    }
    return m_db->deleteMedia(item.id);
}

bool LibraryModel::putBack(qint64 mediaId) const
{
    const std::optional<MediaItem> item = m_db->getById(mediaId);
    if (!item || item->deletedAtMs == 0) {
        return false;
    }
    const QString path = file_trash::moveOut(item->filePath);
    if (path.isEmpty()) {
        qWarning("LibraryModel: could not restore %s", qUtf8Printable(item->filePath));
        return false;
    }
    return m_db->setTrashed(mediaId, path, 0);
}

bool LibraryModel::restoreItem(qint64 mediaId)
{
    if (!m_db || !m_db->isOpen() || !putBack(mediaId)) {
        emit restoreFailed();
        return false;
    }
    reloadEverywhere();
    return true;
}

int LibraryModel::restoreSelected()
{
    if (!m_db || !m_db->isOpen()) {
        return 0;
    }
    int restored = 0;
    for (const qint64 id : std::as_const(m_selectedIds)) {
        restored += putBack(id) ? 1 : 0;
    }
    const bool failed = restored < m_selectedIds.size();
    clearSelection();
    reloadEverywhere();
    if (failed) {
        emit restoreFailed();
    }
    return restored;
}

int LibraryModel::emptyTrash()
{
    if (!m_db || !m_db->isOpen()) {
        return 0;
    }
    MediaQuery query;
    query.typeFilter = m_typeFilter;
    query.trashed = true;
    int erased = 0;
    for (const MediaItem& item : m_db->queryMedia(query)) {
        erased += removeItem(item, true) ? 1 : 0;
    }
    reloadEverywhere();
    return erased;
}

bool LibraryModel::deleteItem(qint64 mediaId, bool removeFileFromDisk, bool quiet)
{
    return removeOne(mediaId, removeFileFromDisk, false, quiet);
}

bool LibraryModel::eraseItem(qint64 mediaId, bool quiet)
{
    return removeOne(mediaId, true, true, quiet);
}

int LibraryModel::deleteSelected(bool removeFilesFromDisk)
{
    return removeSelected(removeFilesFromDisk, false);
}

int LibraryModel::eraseSelected()
{
    return removeSelected(true, true);
}

bool LibraryModel::removeOne(qint64 mediaId, bool removeMediaFile, bool forGood, bool quiet)
{
    if (!m_db || !m_db->isOpen()) {
        return false;
    }

    const std::optional<MediaItem> existing = m_db->getById(mediaId);
    if (!existing) {
        return false;
    }

#ifdef _WIN32
    if (m_thumbnailer) {
        m_thumbnailer->waitForDone();
    }
#endif
    const bool removed = removeItem(*existing, removeMediaFile, forGood);
    if (removed) {
        m_selectedIds.remove(mediaId);
        emit selectionChanged();
        reloadEverywhere();
    } else if (!quiet) {
        emit removeFailed();
    }
    return removed;
}

void LibraryModel::removeSoon(qint64 mediaId, bool forGood)
{
    if (mediaId <= 0 || isLeaving(mediaId)) {
        return;
    }
    m_leaving.append({mediaId, forGood, 0});
    if (!m_leavingTimer.isActive()) {
        m_leavingTimer.start();
    }
}

bool LibraryModel::isLeaving(qint64 mediaId) const
{
    return std::any_of(m_leaving.begin(), m_leaving.end(),
                       [mediaId](const Leaving& entry) { return entry.mediaId == mediaId; });
}

void LibraryModel::removeLeaving()
{
    const QList<Leaving> entries = std::exchange(m_leaving, {});
    for (Leaving entry : entries) {
        const bool last = ++entry.attempts >= kLeavingAttempts;
        if (!removeOne(entry.mediaId, true, entry.forGood, !last) && !last &&
            m_db && m_db->isOpen() && m_db->getById(entry.mediaId)) {
            m_leaving.append(entry);
            continue;
        }
        emit leavingDone(entry.mediaId);
    }
    if (m_leaving.isEmpty()) {
        m_leavingTimer.stop();
    }
}

int LibraryModel::removeSelected(bool removeMediaFiles, bool forGood)
{
    if (!m_db || !m_db->isOpen() || m_selectedIds.isEmpty()) {
        return 0;
    }

#ifdef _WIN32
    if (m_thumbnailer) {
        m_thumbnailer->waitForDone();
    }
#endif
    int deleted = 0;
    for (const qint64 id : std::as_const(m_selectedIds)) {
        const std::optional<MediaItem> item = m_db->getById(id);
        deleted += item && removeItem(*item, removeMediaFiles, forGood) ? 1 : 0;
    }

    const bool failed = deleted < m_selectedIds.size();
    clearSelection();
    reloadEverywhere();
    if (failed) {
        emit removeFailed();
    }
    return deleted;
}

void LibraryModel::openWithDesktop(const QString& localPath)
{
    const QUrl url = QUrl::fromLocalFile(localPath);
#ifdef __linux__
    if (qEnvironmentVariableIsSet("APPDIR")) {
        const QString opener = QStandardPaths::findExecutable(QStringLiteral("xdg-open"));
        if (!opener.isEmpty()) {
            QProcess proc;
            proc.setProgram(opener);
            proc.setArguments({url.toString(QUrl::FullyEncoded)});
            proc.setProcessEnvironment(Thumbnailer::childEnvironment(opener));
            if (proc.startDetached()) {
                return;
            }
        }
    }
#endif
    QDesktopServices::openUrl(url);
}

void LibraryModel::revealInFolder(const QString& filePath) const
{
    if (filePath.isEmpty()) {
        return;
    }
#ifdef _WIN32
    const QString nativePath = QFileInfo(filePath).absoluteFilePath().replace(QLatin1Char('/'), QLatin1Char('\\'));
    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,") + nativePath});
#elif defined(__linux__)
    const QFileInfo info(filePath);
    const QString absPath = info.absoluteFilePath();
#ifdef FRAGMAN_HAS_QT_DBUS
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        QDBusMessage msg = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.FileManager1"),
            QStringLiteral("/org/freedesktop/FileManager1"),
            QStringLiteral("org.freedesktop.FileManager1"),
            QStringLiteral("ShowItems"));
        msg << QStringList{QUrl::fromLocalFile(absPath).toString(QUrl::FullyEncoded)} << QString();
        auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg, 5000));
        const QString folder = info.absolutePath();
        QObject::connect(watcher, &QDBusPendingCallWatcher::finished, watcher, [watcher, folder]() {
            if (watcher->isError()) {
                openWithDesktop(folder);
            }
            watcher->deleteLater();
        });
        return;
    }
#endif
    openWithDesktop(info.absolutePath());
#else
    const QFileInfo info(filePath);
    openWithDesktop(info.absolutePath());
#endif
}

void LibraryModel::copyFileToClipboard(const QString& filePath, const QString& mediaType) const
{
    QClipboard* clipboard = QGuiApplication::clipboard();
    if (!clipboard || filePath.isEmpty() || !QFileInfo::exists(filePath)) {
        return;
    }

    if (mediaType == QStringLiteral("screenshot")) {
        const QImage img(filePath);
        if (!img.isNull()) {
            clipboard->setImage(img);
            return;
        }
    }

    auto* mime = new QMimeData();
    mime->setUrls({QUrl::fromLocalFile(filePath)});
    clipboard->setMimeData(mime);
}

QString LibraryModel::formatBytes(qint64 bytes)
{
    if (bytes <= 0) {
        return QStringLiteral("0 B");
    }
    constexpr double kKb = 1024.0;
    constexpr double kMb = kKb * 1024.0;
    constexpr double kGb = kMb * 1024.0;
    const double val = static_cast<double>(bytes);
    if (val >= kGb) {
        return QStringLiteral("%1 GB").arg(val / kGb, 0, 'f', 2);
    }
    if (val >= kMb) {
        return QStringLiteral("%1 MB").arg(val / kMb, 0, 'f', 1);
    }
    if (val >= kKb) {
        return QStringLiteral("%1 KB").arg(val / kKb, 0, 'f', 0);
    }
    return QStringLiteral("%1 B").arg(bytes);
}

QString LibraryModel::formatDuration(qint64 durationMs)
{
    if (durationMs <= 0) {
        return {};
    }
    const qint64 totalSec = durationMs / 1000;
    const qint64 hours = totalSec / 3600;
    const qint64 mins = (totalSec % 3600) / 60;
    const qint64 secs = totalSec % 60;
    if (hours > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(hours)
            .arg(mins, 2, 10, QLatin1Char('0'))
            .arg(secs, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(mins).arg(secs, 2, 10, QLatin1Char('0'));
}

QString LibraryModel::formatTimestamp(qint64 epochMs)
{
    if (epochMs <= 0) {
        return {};
    }
    return QDateTime::fromMSecsSinceEpoch(epochMs).toString(QStringLiteral("dd.MM.yyyy HH:mm"));
}

}
