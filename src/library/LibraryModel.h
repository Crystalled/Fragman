#pragma once

#include "library/Database.h"

#include <QAbstractListModel>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace fragman {

class Thumbnailer;

class LibraryModel : public QAbstractListModel {
    Q_OBJECT

    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY statsChanged)
    Q_PROPERTY(qint64 totalSizeBytes READ totalSizeBytes NOTIFY statsChanged)
    Q_PROPERTY(QString formattedTotalSize READ formattedTotalSize NOTIFY statsChanged)
    Q_PROPERTY(QString typeFilter READ typeFilter WRITE setTypeFilter NOTIFY filterChanged)
    Q_PROPERTY(QString section READ section WRITE setSection NOTIFY filterChanged)
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY filterChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY filterChanged)
    Q_PROPERTY(QString sortOrder READ sortOrder WRITE setSortOrder NOTIFY filterChanged)
    Q_PROPERTY(QVariantMap sectionCounts READ sectionCounts NOTIFY scopeChanged)
    Q_PROPERTY(QVariantList sources READ sources NOTIFY scopeChanged)
    Q_PROPERTY(QString formattedScopeSize READ formattedScopeSize NOTIFY scopeChanged)
    Q_PROPERTY(int revision READ revision NOTIFY revised)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    Q_PROPERTY(QVariantList recentItems READ recentItems NOTIFY statsChanged)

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

    explicit LibraryModel(Database* db, Thumbnailer* thumbnailer = nullptr, QObject* parent = nullptr);

    void follow(LibraryModel* source);
    void refreshTexts();

    Q_INVOKABLE int rowOf(qint64 mediaId) const;
    Q_INVOKABLE qint64 idAt(int row) const;
    Q_INVOKABLE QString thumbnailAt(int row) const;
    Q_INVOKABLE QString filePathAt(int row) const;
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
    qint64 totalSizeBytes() const;
    QString formattedTotalSize() const;
    QString typeFilter() const;
    QString section() const;
    QString source() const;
    QString searchQuery() const;
    QString sortOrder() const;
    QVariantMap sectionCounts() const;
    QVariantList sources() const;
    QString formattedScopeSize() const;
    int revision() const;
    int selectedCount() const;
    bool hasSelection() const;
    QVariantList recentItems() const;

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
    Q_INVOKABLE bool deleteItem(qint64 mediaId, bool removeFileFromDisk = true);
    Q_INVOKABLE int deleteSelected(bool removeFilesFromDisk = true);
    Q_INVOKABLE void openFile(const QString& filePath) const;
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

private:
    void reloadItems(bool forceReset);
    void reloadEverywhere();
    void scheduleRevision();
    void updateScope(const QList<MediaItem>& scope);
    bool passesFilters(const MediaItem& item) const;
    void applyItems(QList<MediaItem> next, bool forceReset);
    bool removeItemFiles(const MediaItem& item, bool removeMediaFile) const;
    static void openWithDesktop(const QString& localPath);
    static QString formatBytes(qint64 bytes);
    static QString formatDuration(qint64 durationMs);
    static QString formatTimestamp(qint64 epochMs);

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
    QVariantList m_recentItems;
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
