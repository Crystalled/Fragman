#pragma once

#include <QList>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QStringList>

#include <atomic>
#include <optional>

struct sqlite3;
struct sqlite3_stmt;

namespace fragman {

struct MediaItem {
    qint64 id = 0;
    QString filePath;
    QString fileName;
    QString mediaType;
    QString gameName;
    QString windowTitle;
    QString thumbnailPath;
    qint64 createdAtMs = 0;
    qint64 durationMs = 0;
    qint64 fileSizeBytes = 0;
    int width = 0;
    int height = 0;
    bool favorite = false;
    QString tags;
    QString title;
    // Programs heard on every audio track as JSON, {"track title": ["program", ...]}.
    QString audioPrograms;
    // When it was moved to the trash, 0 for everything else.
    qint64 deletedAtMs = 0;
};

struct BookmarkItem {
    qint64 id = 0;
    qint64 mediaId = 0;
    qint64 timestampMs = 0;
    QString label;
    qint64 createdAtMs = 0;
};

struct MediaQuery {
    QString typeFilter = QStringLiteral("all");
    QString gameFilter;
    QString searchText;
    QString sortOrder = QStringLiteral("date_desc");
    bool trashed = false;
};

class Database {
public:
    struct LibraryStats {
        int count = 0;
        qint64 totalSizeBytes = 0;
    };

    Database() = default;
    ~Database();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    bool open(const QString& dbPath);
    void close();
    bool isOpen() const;
    QString databasePath() const;
    void shrinkMemory(bool checkpointWal = true);

    qint64 upsertMedia(const MediaItem& item);
    bool updateThumbnailPath(qint64 mediaId, const QString& thumbnailPath);
    bool updateVideoInfo(qint64 mediaId, qint64 durationMs, int width, int height);
    bool setFavorite(qint64 mediaId, bool favorite);
    bool setTitle(qint64 mediaId, const QString& title);
    int setGame(const QList<qint64>& mediaIds, const QString& gameName);
    bool setGameOfFile(const QString& filePath, const QString& gameName);
    int clearBookmarks(qint64 mediaId);
    int assignAudioPrograms(qint64 sinceMs, qint64 untilMs, const QString& audioPrograms);
    // The file has already moved to newPath. A time of 0 takes the item out of the trash.
    bool setTrashed(qint64 mediaId, const QString& newPath, qint64 deletedAtMs);
    bool deleteMedia(qint64 mediaId);
    int deleteMediaBatch(const QList<qint64>& mediaIds);

    std::optional<MediaItem> getById(qint64 mediaId) const;
    std::optional<MediaItem> getByPath(const QString& filePath) const;
    QList<MediaItem> queryMedia(const MediaQuery& query = {}) const;
    QList<MediaItem> oldestNonFavoriteMedia() const;
    // The ones deleted first come first.
    QList<MediaItem> trashedMedia() const;

    QStringList distinctGames() const;
    LibraryStats libraryStats() const;
    int totalCount() const;
    qint64 totalSizeBytes() const;

    int scanDirectory(const QString& outputDir, bool subfolderByGame, bool onlyOwnFiles = false,
                      const std::atomic_bool* cancel = nullptr);
    int pruneMissingFiles(const std::atomic_bool* cancel = nullptr);
    QSet<qint64> allMediaIds() const;

    qint64 addBookmark(qint64 mediaId, qint64 timestampMs, const QString& label = {});
    bool deleteBookmark(qint64 bookmarkId);
    QList<BookmarkItem> bookmarksForMedia(qint64 mediaId) const;

private:
    bool executeSql(const char* sql) const;
    bool initSchema();
    bool migrateSchema();
    void rememberMounts(const QStringList& mountRoots);
    void adoptTrash(const QString& outputDir, bool subfolderByGame);
    static MediaItem readRow(sqlite3_stmt* stmt);

    mutable QMutex m_mutex;
    sqlite3* m_db = nullptr;
    QString m_dbPath;
    QStringList m_knownMounts;
};

}
