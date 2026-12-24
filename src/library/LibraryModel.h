#pragma once

#include "library/Database.h"

#include <QAbstractListModel>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace clipstudio {

class Thumbnailer;

class LibraryModel : public QAbstractListModel {
    Q_OBJECT

    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY statsChanged)
    Q_PROPERTY(qint64 totalSizeBytes READ totalSizeBytes NOTIFY statsChanged)
    Q_PROPERTY(QString formattedTotalSize READ formattedTotalSize NOTIFY statsChanged)
    Q_PROPERTY(QString typeFilter READ typeFilter WRITE setTypeFilter NOTIFY filterChanged)
    Q_PROPERTY(QString gameFilter READ gameFilter WRITE setGameFilter NOTIFY filterChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY filterChanged)
    Q_PROPERTY(QString sortOrder READ sortOrder WRITE setSortOrder NOTIFY filterChanged)
    Q_PROPERTY(QStringList videoGames READ videoGames NOTIFY statsChanged)
    Q_PROPERTY(QStringList availableGames READ availableGames NOTIFY statsChanged)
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
        DayLabelRole,
        SelectedRole
    };

    explicit LibraryModel(Database* db, Thumbnailer* thumbnailer = nullptr, QObject* parent = nullptr);

    void follow(LibraryModel* source);
    void refreshTexts();

    Q_INVOKABLE int rowOf(qint64 mediaId) const;
    Q_INVOKABLE qint64 idAt(int row) const;
    Q_INVOKABLE QString thumbnailAt(int row) const;
    Q_INVOKABLE QString filePathAt(int row) const;
    Q_INVOKABLE double recentBytesPerSecond() const;

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const;
    int totalCount() const;
    qint64 totalSizeBytes() const;
    QString formattedTotalSize() const;
    QString typeFilter() const;
    QString gameFilter() const;
    QString searchQuery() const;
    QString sortOrder() const;
    QStringList availableGames() const;
    QStringList videoGames() const;
    int selectedCount() const;
    bool hasSelection() const;
    QVariantList recentItems() const;

    void setTypeFilter(const QString& filter);
    void setGameFilter(const QString& game);
    void setSearchQuery(const QString& query);
    void setSortOrder(const QString& order);

    Q_INVOKABLE void reload();
    Q_INVOKABLE void toggleFavorite(qint64 mediaId);
    Q_INVOKABLE void toggleSelection(qint64 mediaId);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE bool isSelected(qint64 mediaId) const;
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

private:
    void reloadItems(bool forceReset);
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
    QStringList m_availableGames;
    QStringList m_videoGames;
    bool m_follower = false;
    QVariantList m_recentItems;
    int m_totalCount = 0;
    bool m_orphansChecked = false;
    qint64 m_totalSizeBytes = 0;

    QString m_typeFilter = QStringLiteral("all");
    QString m_gameFilter;
    QString m_searchQuery;
    QString m_sortOrder = QStringLiteral("date_desc");
};

}
