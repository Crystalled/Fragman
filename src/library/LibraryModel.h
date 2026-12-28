#pragma once

#include "library/Database.h"

#include <QAbstractListModel>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

namespace fragman {

class Thumbnailer;

class LibraryModel : public QAbstractListModel {
    Q_OBJECT

    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY statsChanged)
    Q_PROPERTY(QString formattedTotalSize READ formattedTotalSize NOTIFY statsChanged)
    Q_PROPERTY(QString section READ section WRITE setSection NOTIFY filterChanged)
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY filterChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY filterChanged)
    Q_PROPERTY(QString sortOrder READ sortOrder WRITE setSortOrder NOTIFY filterChanged)
    Q_PROPERTY(QVariantMap sectionCounts READ sectionCounts NOTIFY scopeChanged)
    Q_PROPERTY(QVariantList sources READ sources NOTIFY scopeChanged)
    Q_PROPERTY(QString formattedScopeSize READ formattedScopeSize NOTIFY scopeChanged)
    Q_PROPERTY(int trashDays READ trashDays CONSTANT)
    Q_PROPERTY(int revision READ revision NOTIFY revised)
    // Changes only when items come, go, move, take another shape or turn out to be of another game.
    Q_PROPERTY(int layoutRevision READ layoutRevision NOTIFY layoutRevised)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)

public:
    enum Roles {
        MediaIdRole = Qt::UserRole + 1,
        FilePathRole,
        FileNameRole,
        MediaTypeRole,
        GameNameRole,
        WindowTitleRole,
        ThumbnailUrlRole,
        CreatedAtMsRole,
        FormattedDateRole,
        DurationMsRole,
        FormattedDurationRole,
        FileSizeBytesRole,
        FormattedSizeRole,
        WidthRole,
        HeightRole,
        ResolutionTextRole,
        FavoriteRole,
        TitleRole,
        SubtitleRole,
        SelectedRole
    };

    // Value of source() that lets every game or program through. An empty source means "unknown".
    static constexpr QLatin1StringView kAnySource{"*"};
    // Deleted items are erased after this many days.
    static constexpr int kTrashDays = 30;

    ~LibraryModel() override;
    explicit LibraryModel(Database* db, Thumbnailer* thumbnailer = nullptr, QObject* parent = nullptr);

    void follow(LibraryModel* source);
    void refreshTexts();

    Q_INVOKABLE int rowOf(qint64 mediaId) const;
    Q_INVOKABLE qint64 idAt(int row) const;
    Q_INVOKABLE QString thumbnailAt(int row) const;
    Q_INVOKABLE double recentBytesPerSecond() const;
    Q_INVOKABLE QVariantMap itemAt(int row) const;
    Q_INVOKABLE QList<qreal> aspectRatios() const;
    // Clips recorded within 90 minutes of each other, latest first. Trimmed copies are left out.
    Q_INVOKABLE QVariantList sessions(int limit) const;
    Q_INVOKABLE QList<qint64> latestScreenshots(int limit) const;

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const;
    int totalCount() const;
    QString formattedTotalSize() const;
    QString section() const;
    QString source() const;
    QString searchQuery() const;
    QString sortOrder() const;
    QVariantMap sectionCounts() const;
    QVariantList sources() const;
    QString formattedScopeSize() const;
    int trashDays() const { return kTrashDays; }
    int revision() const;
    int layoutRevision() const { return m_layoutRevision; }
    int selectedCount() const;
    bool hasSelection() const;

    void setTypeFilter(const QString& filter);
    void setSection(const QString& section);
    void setSource(const QString& source);
    void setSearchQuery(const QString& query);
    void setSortOrder(const QString& order);

    Q_INVOKABLE void reload();
    Q_INVOKABLE void toggleFavorite(qint64 mediaId);
    Q_INVOKABLE void toggleSelection(qint64 mediaId);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE bool isSelected(qint64 mediaId) const;
    // Selected items from the oldest to the newest.
    Q_INVOKABLE QVariantList selectedItems() const;
    Q_INVOKABLE QVariantList dragIds(qint64 mediaId) const;
    Q_INVOKABLE void setGame(const QVariantList& mediaIds, const QString& gameName);
    // Moves to the trash, or erases what is there already.
    Q_INVOKABLE bool deleteItem(qint64 mediaId, bool removeFileFromDisk = true, bool quiet = false);
    Q_INVOKABLE int deleteSelected(bool removeFilesFromDisk = true);
    // Past the trash.
    Q_INVOKABLE bool eraseItem(qint64 mediaId, bool quiet = false);
    Q_INVOKABLE int eraseSelected();
    // For a file that is still open: tries again for a while, even when the page is gone.
    Q_INVOKABLE void removeSoon(qint64 mediaId, bool forGood);
    Q_INVOKABLE bool isLeaving(qint64 mediaId) const;
    Q_INVOKABLE bool restoreItem(qint64 mediaId);
    Q_INVOKABLE int restoreSelected();
    Q_INVOKABLE int emptyTrash();
    Q_INVOKABLE void revealInFolder(const QString& filePath) const;
    Q_INVOKABLE void copyFileToClipboard(const QString& filePath, const QString& mediaType) const;

public slots:
    void onVideoInfoReady(qint64 mediaId, qint64 durationMs, int width, int height);
    void onThumbnailReady(qint64 mediaId, const QString& thumbnailPath);

signals:
    void countChanged();
    void contentChanged();
    void statsChanged();
    void filterChanged();
    void selectionChanged();
    void scopeChanged();
    void revised();
    void layoutRevised();
    // Another program may be using the file.
    void removeFailed();
    void restoreFailed();
    void leavingDone(qint64 mediaId);

private:
    void reloadItems(bool forceReset);
    void reloadEverywhere();
    void scheduleRevision();
    void scheduleLayoutRevision();
    void updateScope(const QList<MediaItem>& live, const QList<MediaItem>& trashed);
    bool passesFilters(const MediaItem& item) const;
    void applyItems(QList<MediaItem> next, bool forceReset);
    bool removeItem(const MediaItem& item, bool removeMediaFile, bool forGood = false);
    bool removeOne(qint64 mediaId, bool removeMediaFile, bool forGood, bool quiet);
    int removeSelected(bool removeMediaFiles, bool forGood);
    void removeLeaving();
    bool putBack(qint64 mediaId) const;
    bool showsTrash() const;
    static void openWithDesktop(const QString& localPath);
    static QString formatBytes(qint64 bytes);
    static QString formatDuration(qint64 durationMs);
    static QString formatTimestamp(qint64 epochMs);

    struct Leaving {
        qint64 mediaId = 0;
        bool forGood = false;
        int attempts = 0;
    };

    Database* m_db = nullptr;
    Thumbnailer* m_thumbnailer = nullptr;
    QList<MediaItem> m_items;
    QSet<qint64> m_selectedIds;
    LibraryModel* m_leader = nullptr;
    QVariantMap m_sectionCounts;
    QVariantList m_sources;
    qint64 m_scopeSizeBytes = 0;
    double m_recentBytesPerSecond = 0.0;
    int m_revision = 0;
    bool m_revisionPending = false;
    int m_layoutRevision = 0;
    bool m_layoutPending = false;
    QTimer m_revisionTimer;
    QTimer m_leavingTimer;
    QList<Leaving> m_leaving;
    QSet<QString> m_seenThumbnails;
    int m_totalCount = 0;
    bool m_orphansChecked = false;
    qint64 m_totalSizeBytes = 0;

    QString m_typeFilter = QStringLiteral("all");
    QString m_section = QStringLiteral("all");
    QString m_source = kAnySource;
    QString m_searchQuery;
    QString m_sortOrder = QStringLiteral("date_desc");
};

}
