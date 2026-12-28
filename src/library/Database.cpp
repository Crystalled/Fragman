#include "library/Database.h"

#include "library/FileTrash.h"
#include "library/GameNames.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QPair>
#include <QStorageInfo>

#include <algorithm>
#include <utility>
#include <sqlite3.h>

namespace fragman {

namespace {

QString inferMediaType(const QFileInfo& info)
{
    const QString extLower = info.suffix().toLower();
    const QString baseName = info.completeBaseName();
    const bool inExports =
        info.dir().dirName().compare(QStringLiteral("Exports"), Qt::CaseInsensitive) == 0;
    if (extLower == QStringLiteral("gif") || (inExports && extLower == QStringLiteral("webp"))) {
        return QStringLiteral("clip");
    }
    if (extLower == QStringLiteral("png") || extLower == QStringLiteral("webp") ||
        extLower == QStringLiteral("jpg") || extLower == QStringLiteral("jpeg")) {
        return QStringLiteral("screenshot");
    }
    // Name of clips saved outside a game.
    static const QRegularExpression savedReplay(QStringLiteral("^Fragman_\\d{4}-"));
    if (inExports || savedReplay.match(baseName).hasMatch() || baseName.contains(QStringLiteral("replay"), Qt::CaseInsensitive) ||
        baseName.contains(QStringLiteral("clip"), Qt::CaseInsensitive)) {
        return QStringLiteral("clip");
    }
    return QStringLiteral("recording");
}

QString inferGameName(const QFileInfo& info, const QDir& rootDir, bool subfolderByGame)
{
    if (subfolderByGame) {
        const QString rel = rootDir.relativeFilePath(info.absolutePath());
        if (!rel.isEmpty() && rel != QStringLiteral(".") && !rel.startsWith(QStringLiteral(".."))) {
            const QString topDir = rel.section(QLatin1Char('/'), 0, 0);
            if (!topDir.isEmpty() &&
                !topDir.startsWith(QLatin1Char('.')) &&
                topDir.compare(QStringLiteral("Screenshots"), Qt::CaseInsensitive) != 0 &&
                topDir.compare(QStringLiteral("Exports"), Qt::CaseInsensitive) != 0) {
                return game_names::fromProcess(topDir);
            }
        }
    }
    const QString stem = info.completeBaseName();
    const int sep = stem.indexOf(QLatin1Char('_'));
    static const QRegularExpression date(QStringLiteral("^\\d{4}-\\d{2}-\\d{2}$"));
    if (sep <= 0 || date.match(stem.left(sep)).hasMatch()) {
        return {};
    }
    return game_names::fromProcess(stem.left(sep));
}

QString nearestExistingDir(const QString& filePath)
{
    QString dir = QFileInfo(filePath).absolutePath();
    while (!QFileInfo::exists(dir)) {
        const QString parent = QFileInfo(dir).absolutePath();
        if (parent == dir) {
            break;
        }
        dir = parent;
    }
    return dir;
}

bool isUnderPath(const QString& path, const QString& root)
{
    return path.startsWith(root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/'));
}

bool isOnDetachedVolume(const QString& filePath, const QString& currentMount, const QStringList& knownMounts)
{
    for (const QString& mount : knownMounts) {
        if (isUnderPath(filePath, mount) && currentMount != mount && !isUnderPath(currentMount, mount)) {
            return true;
        }
    }
#ifdef __linux__
    for (const char* prefix : {"/run/media", "/media", "/mnt"}) {
        const QString root = QLatin1String(prefix);
        if (isUnderPath(filePath, root) && currentMount != root && !isUnderPath(currentMount, root)) {
            return true;
        }
    }
#endif
    return false;
}

constexpr const char* kUpsertMediaSqlBody =
    "INSERT INTO media_items ("
    " file_path, file_name, media_type, game_name, window_title,"
    " thumbnail_path, created_at_ms, duration_ms, file_size_bytes,"
    " width, height, favorite, tags"
    ") VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13) "
    "ON CONFLICT(file_path) DO UPDATE SET"
    " file_name = excluded.file_name,"
    " media_type = excluded.media_type,"
    " game_name = CASE WHEN excluded.game_name <> '' THEN excluded.game_name ELSE media_items.game_name END,"
    " window_title = CASE WHEN excluded.window_title <> '' THEN excluded.window_title ELSE media_items.window_title END,"
    " thumbnail_path = CASE WHEN excluded.thumbnail_path <> '' THEN excluded.thumbnail_path ELSE media_items.thumbnail_path END,"
    " created_at_ms = excluded.created_at_ms,"
    " duration_ms = CASE WHEN excluded.duration_ms > 0 THEN excluded.duration_ms ELSE media_items.duration_ms END,"
    " file_size_bytes = excluded.file_size_bytes,"
    " width = CASE WHEN excluded.width > 0 THEN excluded.width ELSE media_items.width END,"
    " height = CASE WHEN excluded.height > 0 THEN excluded.height ELSE media_items.height END";

void bindUpsertStatement(sqlite3_stmt* stmt, const MediaItem& item)
{
    const QString resolvedName = item.fileName.isEmpty()
        ? QFileInfo(item.filePath).fileName()
        : item.fileName;
    const qint64 createdMs = item.createdAtMs > 0
        ? item.createdAtMs
        : QDateTime::currentMSecsSinceEpoch();

    auto bindText = [&](int idx, const QString& s) {
        const QByteArray utf8 = s.toUtf8();
        sqlite3_bind_text(stmt, idx, utf8.constData(), utf8.size(), SQLITE_TRANSIENT);
    };

    bindText(1, item.filePath);
    bindText(2, resolvedName);
    bindText(3, item.mediaType.isEmpty() ? QStringLiteral("clip") : item.mediaType);
    bindText(4, item.gameName);
    bindText(5, item.windowTitle);
    bindText(6, item.thumbnailPath);
    sqlite3_bind_int64(stmt, 7, createdMs);
    sqlite3_bind_int64(stmt, 8, item.durationMs);
    sqlite3_bind_int64(stmt, 9, item.fileSizeBytes);
    sqlite3_bind_int(stmt, 10, item.width);
    sqlite3_bind_int(stmt, 11, item.height);
    sqlite3_bind_int(stmt, 12, item.favorite ? 1 : 0);
    bindText(13, item.tags);
}

// Changes that belong together. Rolled back unless commit() succeeds.
class Transaction {
public:
    explicit Transaction(sqlite3* db)
        : m_db(db)
        , m_open(run("BEGIN IMMEDIATE TRANSACTION;"))
    {
    }
    ~Transaction()
    {
        if (m_open) {
            run("ROLLBACK;");
        }
    }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;

    bool isOpen() const { return m_open; }
    bool commit()
    {
        if (!m_open || !run("COMMIT;")) {
            return false;
        }
        m_open = false;
        return true;
    }

private:
    bool run(const char* sql)
    {
        if (sqlite3_exec(m_db, sql, nullptr, nullptr, nullptr) == SQLITE_OK) {
            return true;
        }
        qWarning("Database: %s failed: %s", sql, sqlite3_errmsg(m_db));
        return false;
    }

    sqlite3* m_db;
    bool m_open;
};

}

Database::~Database()
{
    close();
}

bool Database::open(const QString& dbPath)
{
    QMutexLocker locker(&m_mutex);
    if (dbPath.trimmed().isEmpty()) {
        return false;
    }
    if (m_db) {
        sqlite3_close(m_db);
        m_db = nullptr;
    }

    const QFileInfo info(dbPath);
    if (!QDir().mkpath(info.absolutePath())) {
        qWarning("Database: failed to create parent directory '%s'.", qUtf8Printable(info.absolutePath()));
        return false;
    }

    const QByteArray pathUtf8 = dbPath.toUtf8();
    if (sqlite3_open_v2(pathUtf8.constData(), &m_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        qWarning("Database: sqlite3_open_v2 failed for '%s': %s",
                 qUtf8Printable(dbPath),
                 m_db ? sqlite3_errmsg(m_db) : "out of memory");
        if (m_db) {
            sqlite3_close(m_db);
            m_db = nullptr;
        }
        return false;
    }

    sqlite3_busy_timeout(m_db, 3000);
    m_dbPath = dbPath;

    executeSql("PRAGMA journal_mode=WAL;");
    executeSql("PRAGMA synchronous=NORMAL;");
    executeSql("PRAGMA foreign_keys=ON;");
    executeSql("PRAGMA temp_store=MEMORY;");
    executeSql("PRAGMA cache_size=-2000;");

    if (!initSchema()) {
        sqlite3_close(m_db);
        m_db = nullptr;
        m_dbPath.clear();
        return false;
    }

    m_knownMounts.clear();
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, "SELECT root_path FROM known_mounts;", -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            m_knownMounts.append(QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0))));
        }
        sqlite3_finalize(stmt);
    }
    return true;
}

void Database::close()
{
    QMutexLocker locker(&m_mutex);
    if (m_db) {
        sqlite3_close(m_db);
        m_db = nullptr;
    }
    m_dbPath.clear();
}

bool Database::isOpen() const
{
    QMutexLocker locker(&m_mutex);
    return m_db != nullptr;
}

QString Database::databasePath() const
{
    QMutexLocker locker(&m_mutex);
    return m_dbPath;
}

void Database::shrinkMemory(bool checkpointWal)
{
    QMutexLocker locker(&m_mutex);
    if (!m_db) {
        return;
    }
    if (checkpointWal) {
        sqlite3_wal_checkpoint_v2(m_db, nullptr, SQLITE_CHECKPOINT_TRUNCATE, nullptr, nullptr);
    }
    executeSql("PRAGMA shrink_memory;");
    sqlite3_db_release_memory(m_db);
}

bool Database::executeSql(const char* sql) const
{
    if (!m_db) {
        return false;
    }
    char* errMsg = nullptr;
    const int rc = sqlite3_exec(m_db, sql, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        qWarning("Database: SQL error (%d): %s", rc, errMsg ? errMsg : "unknown");
        sqlite3_free(errMsg);
        return false;
    }
    return true;
}

bool Database::initSchema()
{
    const char* ddl = R"SQL(
        CREATE TABLE IF NOT EXISTS media_items (
            id              INTEGER PRIMARY KEY AUTOINCREMENT,
            file_path       TEXT NOT NULL UNIQUE,
            file_name       TEXT NOT NULL,
            media_type      TEXT NOT NULL,
            game_name       TEXT NOT NULL DEFAULT '',
            window_title    TEXT NOT NULL DEFAULT '',
            thumbnail_path  TEXT NOT NULL DEFAULT '',
            created_at_ms   INTEGER NOT NULL,
            duration_ms     INTEGER NOT NULL DEFAULT 0,
            file_size_bytes INTEGER NOT NULL DEFAULT 0,
            width           INTEGER NOT NULL DEFAULT 0,
            height          INTEGER NOT NULL DEFAULT 0,
            favorite        INTEGER NOT NULL DEFAULT 0,
            tags            TEXT NOT NULL DEFAULT ''
        );
        CREATE INDEX IF NOT EXISTS idx_media_created ON media_items(created_at_ms DESC);
        CREATE INDEX IF NOT EXISTS idx_media_type ON media_items(media_type);
        CREATE INDEX IF NOT EXISTS idx_media_game ON media_items(game_name);
        CREATE INDEX IF NOT EXISTS idx_media_favorite ON media_items(favorite);

        CREATE TABLE IF NOT EXISTS bookmarks (
            id            INTEGER PRIMARY KEY AUTOINCREMENT,
            media_id      INTEGER NOT NULL REFERENCES media_items(id) ON DELETE CASCADE,
            timestamp_ms  INTEGER NOT NULL,
            label         TEXT NOT NULL DEFAULT '',
            created_at_ms INTEGER NOT NULL
        );
        CREATE INDEX IF NOT EXISTS idx_bookmarks_media ON bookmarks(media_id, timestamp_ms);

        CREATE TABLE IF NOT EXISTS known_mounts (
            root_path     TEXT PRIMARY KEY
        ) WITHOUT ROWID;
    )SQL";

    return executeSql(ddl) && migrateSchema();
}

bool Database::migrateSchema()
{
    sqlite3_stmt* stmt = nullptr;
    bool hasTitle = false;
    bool hasAudioPrograms = false;
    bool hasDeletedAt = false;
    if (sqlite3_prepare_v2(m_db, "PRAGMA table_info(media_items);", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* name = sqlite3_column_text(stmt, 1);
        hasTitle = hasTitle || (name && qstrcmp(reinterpret_cast<const char*>(name), "title") == 0);
        hasAudioPrograms = hasAudioPrograms ||
            (name && qstrcmp(reinterpret_cast<const char*>(name), "audio_programs") == 0);
        hasDeletedAt = hasDeletedAt || (name && qstrcmp(reinterpret_cast<const char*>(name), "deleted_at_ms") == 0);
    }
    sqlite3_finalize(stmt);
    if (!hasTitle && !executeSql("ALTER TABLE media_items ADD COLUMN title TEXT NOT NULL DEFAULT '';")) {
        return false;
    }
    if (!hasAudioPrograms && !executeSql("ALTER TABLE media_items ADD COLUMN audio_programs TEXT NOT NULL DEFAULT '';")) {
        return false;
    }

    if (!hasDeletedAt && !executeSql("ALTER TABLE media_items ADD COLUMN deleted_at_ms INTEGER NOT NULL DEFAULT 0;")) {
        return false;
    }

    int version = 0;
    if (sqlite3_prepare_v2(m_db, "PRAGMA user_version;", -1, &stmt, nullptr) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            version = sqlite3_column_int(stmt, 0);
        }
        sqlite3_finalize(stmt);
    }
    constexpr int kReplayTypeVersion = 2;
    if (version < kReplayTypeVersion &&
        !executeSql("UPDATE media_items SET media_type = 'clip' "
                    "WHERE media_type = 'recording' AND file_name GLOB 'Fragman_[0-9][0-9][0-9][0-9]-*';")) {
        return false;
    }
    constexpr int kGameNamesVersion = 1;
    if (version >= kGameNamesVersion) {
        return version >= kReplayTypeVersion || executeSql("PRAGMA user_version = 2;");
    }

    QStringList stored;
    if (sqlite3_prepare_v2(m_db, "SELECT DISTINCT game_name FROM media_items WHERE game_name <> '';", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* txt = sqlite3_column_text(stmt, 0);
        stored.append(QString::fromUtf8(reinterpret_cast<const char*>(txt)));
    }
    sqlite3_finalize(stmt);

    if (!executeSql("BEGIN IMMEDIATE TRANSACTION;")) {
        return false;
    }
    bool ok = sqlite3_prepare_v2(m_db, "UPDATE media_items SET game_name = ?1 WHERE game_name = ?2;", -1, &stmt, nullptr) == SQLITE_OK;
    for (const QString& name : std::as_const(stored)) {
        const QString resolved = game_names::fromProcess(name);
        if (!ok || resolved == name) {
            continue;
        }
        const QByteArray next = resolved.toUtf8();
        const QByteArray previous = name.toUtf8();
        sqlite3_reset(stmt);
        sqlite3_bind_text(stmt, 1, next.constData(), next.size(), SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, previous.constData(), previous.size(), SQLITE_TRANSIENT);
        ok = sqlite3_step(stmt) == SQLITE_DONE;
    }
    sqlite3_finalize(stmt);
    ok = ok && executeSql("PRAGMA user_version = 2;");
    executeSql(ok ? "COMMIT;" : "ROLLBACK;");
    return ok;
}

MediaItem Database::readRow(sqlite3_stmt* stmt)
{
    auto textCol = [&](int col) -> QString {
        const unsigned char* txt = sqlite3_column_text(stmt, col);
        return txt ? QString::fromUtf8(reinterpret_cast<const char*>(txt)) : QString();
    };

    MediaItem item;
    item.id = sqlite3_column_int64(stmt, 0);
    item.filePath = textCol(1);
    item.fileName = textCol(2);
    item.mediaType = textCol(3);
    item.gameName = textCol(4);
    item.windowTitle = textCol(5);
    item.thumbnailPath = textCol(6);
    item.createdAtMs = sqlite3_column_int64(stmt, 7);
    item.durationMs = sqlite3_column_int64(stmt, 8);
    item.fileSizeBytes = sqlite3_column_int64(stmt, 9);
    item.width = sqlite3_column_int(stmt, 10);
    item.height = sqlite3_column_int(stmt, 11);
    item.favorite = sqlite3_column_int(stmt, 12) != 0;
    item.tags = textCol(13);
    item.title = textCol(14);
    item.audioPrograms = textCol(15);
    item.deletedAtMs = sqlite3_column_int64(stmt, 16);
    return item;
}

qint64 Database::upsertMedia(const MediaItem& item)
{
    if (item.filePath.isEmpty()) {
        return 0;
    }
    if (QFileInfo::exists(item.filePath)) {
        rememberMounts({QStorageInfo(QFileInfo(item.filePath).absolutePath()).rootPath()});
    }

    QMutexLocker locker(&m_mutex);
    if (!m_db) {
        return 0;
    }

    const QByteArray sqlUtf8 = QByteArray(kUpsertMediaSqlBody) + " RETURNING id;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, sqlUtf8.constData(), -1, &stmt, nullptr) != SQLITE_OK) {
        qWarning("Database: upsertMedia prepare failed: %s", sqlite3_errmsg(m_db));
        return 0;
    }

    bindUpsertStatement(stmt, item);

    qint64 rowId = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        rowId = sqlite3_column_int64(stmt, 0);
    } else {
        qWarning("Database: upsertMedia step failed: %s", sqlite3_errmsg(m_db));
    }
    sqlite3_finalize(stmt);
    return rowId;
}

bool Database::updateThumbnailPath(qint64 mediaId, const QString& thumbnailPath)
{
    QMutexLocker locker(&m_mutex);
    if (!m_db || mediaId <= 0) {
        return false;
    }

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, "UPDATE media_items SET thumbnail_path = ?1 WHERE id = ?2;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    const QByteArray utf8 = thumbnailPath.toUtf8();
    sqlite3_bind_text(stmt, 1, utf8.constData(), utf8.size(), SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, mediaId);
    const bool ok = (sqlite3_step(stmt) == SQLITE_DONE) && (sqlite3_changes(m_db) > 0);
    sqlite3_finalize(stmt);
    return ok;
}

bool Database::updateVideoInfo(qint64 mediaId, qint64 durationMs, int width, int height)
{
    QMutexLocker locker(&m_mutex);
    if (!m_db || mediaId <= 0) {
        return false;
    }

    static const char* kSql =
        "UPDATE media_items SET "
        "duration_ms = CASE WHEN ?1 > 0 THEN ?1 ELSE duration_ms END, "
        "width = CASE WHEN ?2 > 0 THEN ?2 ELSE width END, "
        "height = CASE WHEN ?3 > 0 THEN ?3 ELSE height END "
        "WHERE id = ?4;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, kSql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int64(stmt, 1, durationMs);
    sqlite3_bind_int(stmt, 2, width);
    sqlite3_bind_int(stmt, 3, height);
    sqlite3_bind_int64(stmt, 4, mediaId);
    const bool ok = (sqlite3_step(stmt) == SQLITE_DONE) && (sqlite3_changes(m_db) > 0);
    sqlite3_finalize(stmt);
    return ok;
}

bool Database::setFavorite(qint64 mediaId, bool favorite)
{
    QMutexLocker locker(&m_mutex);
    if (!m_db || mediaId <= 0) {
        return false;
    }

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, "UPDATE media_items SET favorite = ?1 WHERE id = ?2;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int(stmt, 1, favorite ? 1 : 0);
    sqlite3_bind_int64(stmt, 2, mediaId);
    const bool ok = (sqlite3_step(stmt) == SQLITE_DONE) && (sqlite3_changes(m_db) > 0);
    sqlite3_finalize(stmt);
    return ok;
}

bool Database::setTitle(qint64 mediaId, const QString& title)
{
    QMutexLocker locker(&m_mutex);
    sqlite3_stmt* stmt = nullptr;
    if (!m_db || mediaId <= 0 ||
        sqlite3_prepare_v2(m_db, "UPDATE media_items SET title = ?1 WHERE id = ?2;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    const QByteArray utf8 = title.trimmed().left(120).toUtf8();
    sqlite3_bind_text(stmt, 1, utf8.constData(), utf8.size(), SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, mediaId);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(m_db) > 0;
    sqlite3_finalize(stmt);
    return ok;
}

int Database::setGame(const QList<qint64>& mediaIds, const QString& gameName)
{
    QMutexLocker locker(&m_mutex);
    if (!m_db || mediaIds.isEmpty()) {
        return 0;
    }
    Transaction transaction(m_db);
    sqlite3_stmt* stmt = nullptr;
    if (!transaction.isOpen() ||
        sqlite3_prepare_v2(m_db, "UPDATE media_items SET game_name = ?1 WHERE id = ?2;", -1, &stmt, nullptr) != SQLITE_OK) {
        return 0;
    }
    const QByteArray utf8 = gameName.trimmed().left(120).toUtf8();
    sqlite3_bind_text(stmt, 1, utf8.constData(), utf8.size(), SQLITE_TRANSIENT);
    int changed = 0;
    for (const qint64 id : mediaIds) {
        sqlite3_reset(stmt);
        sqlite3_bind_int64(stmt, 2, id);
        if (sqlite3_step(stmt) == SQLITE_DONE) {
            changed += sqlite3_changes(m_db);
        }
    }
    sqlite3_finalize(stmt);
    return transaction.commit() ? changed : 0;
}

bool Database::setGameOfFile(const QString& filePath, const QString& gameName)
{
    QMutexLocker locker(&m_mutex);
    sqlite3_stmt* stmt = nullptr;
    if (!m_db ||
        sqlite3_prepare_v2(m_db, "UPDATE media_items SET game_name = ?1 WHERE file_path = ?2;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    const QByteArray game = gameName.toUtf8();
    const QByteArray path = filePath.toUtf8();
    sqlite3_bind_text(stmt, 1, game.constData(), game.size(), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, path.constData(), path.size(), SQLITE_TRANSIENT);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(m_db) > 0;
    sqlite3_finalize(stmt);
    return ok;
}

int Database::assignAudioPrograms(qint64 sinceMs, qint64 untilMs, const QString& audioPrograms)
{
    QMutexLocker locker(&m_mutex);
    sqlite3_stmt* stmt = nullptr;
    if (!m_db || audioPrograms.isEmpty() ||
        sqlite3_prepare_v2(m_db,
            "UPDATE media_items SET audio_programs = ?1 WHERE audio_programs = '' AND media_type <> 'screenshot' "
            "AND created_at_ms BETWEEN ?2 AND ?3;", -1, &stmt, nullptr) != SQLITE_OK) {
        return 0;
    }
    const QByteArray utf8 = audioPrograms.toUtf8();
    sqlite3_bind_text(stmt, 1, utf8.constData(), utf8.size(), SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, sinceMs);
    sqlite3_bind_int64(stmt, 3, untilMs);
    const int changed = sqlite3_step(stmt) == SQLITE_DONE ? sqlite3_changes(m_db) : 0;
    sqlite3_finalize(stmt);
    return changed;
}

bool Database::setTrashed(qint64 mediaId, const QString& newPath, qint64 deletedAtMs)
{
    QMutexLocker locker(&m_mutex);
    sqlite3_stmt* stmt = nullptr;
    if (!m_db || sqlite3_prepare_v2(m_db,
            "UPDATE media_items SET file_path = ?1, file_name = ?2, deleted_at_ms = ?3 WHERE id = ?4;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    const QByteArray path = newPath.toUtf8();
    const QByteArray name = QFileInfo(newPath).fileName().toUtf8();
    sqlite3_bind_text(stmt, 1, path.constData(), path.size(), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, name.constData(), name.size(), SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 3, deletedAtMs);
    sqlite3_bind_int64(stmt, 4, mediaId);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(m_db) > 0;
    sqlite3_finalize(stmt);
    return ok;
}

bool Database::deleteMedia(qint64 mediaId)
{
    QMutexLocker locker(&m_mutex);
    if (!m_db || mediaId <= 0) {
        return false;
    }

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, "DELETE FROM media_items WHERE id = ?1;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int64(stmt, 1, mediaId);
    const bool ok = (sqlite3_step(stmt) == SQLITE_DONE) && (sqlite3_changes(m_db) > 0);
    sqlite3_finalize(stmt);
    return ok;
}

int Database::deleteMediaBatch(const QList<qint64>& mediaIds)
{
    QMutexLocker locker(&m_mutex);
    if (!m_db || mediaIds.isEmpty()) {
        return 0;
    }

    Transaction transaction(m_db);
    sqlite3_stmt* stmt = nullptr;
    if (!transaction.isOpen() ||
        sqlite3_prepare_v2(m_db, "DELETE FROM media_items WHERE id = ?1;", -1, &stmt, nullptr) != SQLITE_OK) {
        return 0;
    }

    int deleted = 0;
    for (const qint64 id : mediaIds) {
        sqlite3_reset(stmt);
        sqlite3_bind_int64(stmt, 1, id);
        if (sqlite3_step(stmt) == SQLITE_DONE) {
            deleted += sqlite3_changes(m_db);
        }
    }
    sqlite3_finalize(stmt);
    return transaction.commit() ? deleted : 0;
}

std::optional<MediaItem> Database::getById(qint64 mediaId) const
{
    QMutexLocker locker(&m_mutex);
    if (!m_db || mediaId <= 0) {
        return std::nullopt;
    }

    const char* sql =
        "SELECT id, file_path, file_name, media_type, game_name, window_title, "
        "thumbnail_path, created_at_ms, duration_ms, file_size_bytes, width, height, favorite, tags, title, audio_programs, deleted_at_ms "
        "FROM media_items WHERE id = ?1;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_int64(stmt, 1, mediaId);

    std::optional<MediaItem> result;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        result = readRow(stmt);
    }
    sqlite3_finalize(stmt);
    return result;
}

std::optional<MediaItem> Database::getByPath(const QString& filePath) const
{
    QMutexLocker locker(&m_mutex);
    if (!m_db || filePath.isEmpty()) {
        return std::nullopt;
    }

    const char* sql =
        "SELECT id, file_path, file_name, media_type, game_name, window_title, "
        "thumbnail_path, created_at_ms, duration_ms, file_size_bytes, width, height, favorite, tags, title, audio_programs, deleted_at_ms "
        "FROM media_items WHERE file_path = ?1;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    const QByteArray utf8 = filePath.toUtf8();
    sqlite3_bind_text(stmt, 1, utf8.constData(), utf8.size(), SQLITE_TRANSIENT);

    std::optional<MediaItem> result;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        result = readRow(stmt);
    }
    sqlite3_finalize(stmt);
    return result;
}

QList<MediaItem> Database::queryMedia(const MediaQuery& query) const
{
    QMutexLocker locker(&m_mutex);
    QList<MediaItem> items;
    if (!m_db) {
        return items;
    }

    QStringList conditions{query.trashed ? QStringLiteral("deleted_at_ms <> 0") : QStringLiteral("deleted_at_ms = 0")};
    if (query.typeFilter == QStringLiteral("video")) {
        conditions << QStringLiteral("(media_type IN ('clip', 'recording'))");
    } else if (query.typeFilter == QStringLiteral("clip") ||
               query.typeFilter == QStringLiteral("recording") ||
               query.typeFilter == QStringLiteral("screenshot")) {
        conditions << QStringLiteral("media_type = ?1");
    } else if (query.typeFilter == QStringLiteral("favorites")) {
        conditions << QStringLiteral("favorite = 1");
    }

    if (!query.gameFilter.isEmpty()) {
        conditions << QStringLiteral("game_name = ?2");
    }
    if (!query.searchText.trimmed().isEmpty()) {
        conditions << QStringLiteral("(file_name LIKE ?3 ESCAPE '\\' OR game_name LIKE ?3 ESCAPE '\\' OR window_title LIKE ?3 ESCAPE '\\' OR title LIKE ?3 ESCAPE '\\')");
    }

    QString orderClause = QStringLiteral("created_at_ms DESC, id DESC");
    if (query.sortOrder == QStringLiteral("date_asc")) {
        orderClause = QStringLiteral("created_at_ms ASC, id ASC");
    } else if (query.sortOrder == QStringLiteral("size_desc")) {
        orderClause = QStringLiteral("file_size_bytes DESC, created_at_ms DESC");
    } else if (query.sortOrder == QStringLiteral("size_asc")) {
        orderClause = QStringLiteral("file_size_bytes ASC, created_at_ms DESC");
    } else if (query.sortOrder == QStringLiteral("name_asc")) {
        orderClause = QStringLiteral("file_name COLLATE NOCASE ASC, id DESC");
    }

    QString sql = QStringLiteral(
        "SELECT id, file_path, file_name, media_type, game_name, window_title, "
        "thumbnail_path, created_at_ms, duration_ms, file_size_bytes, width, height, favorite, tags, title, audio_programs, deleted_at_ms "
        "FROM media_items");
    sql += QStringLiteral(" WHERE ") + conditions.join(QStringLiteral(" AND "));
    sql += QStringLiteral(" ORDER BY ") + orderClause + QLatin1Char(';');

    const QByteArray sqlUtf8 = sql.toUtf8();
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, sqlUtf8.constData(), -1, &stmt, nullptr) != SQLITE_OK) {
        qWarning("Database: queryMedia prepare failed: %s", sqlite3_errmsg(m_db));
        return items;
    }

    if (query.typeFilter == QStringLiteral("clip") ||
        query.typeFilter == QStringLiteral("recording") ||
        query.typeFilter == QStringLiteral("screenshot")) {
        const QByteArray t = query.typeFilter.toUtf8();
        sqlite3_bind_text(stmt, 1, t.constData(), t.size(), SQLITE_TRANSIENT);
    }
    if (!query.gameFilter.isEmpty()) {
        const QByteArray g = query.gameFilter.toUtf8();
        sqlite3_bind_text(stmt, 2, g.constData(), g.size(), SQLITE_TRANSIENT);
    }
    if (!query.searchText.trimmed().isEmpty()) {
        QString escaped = query.searchText.trimmed();
        escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        escaped.replace(QLatin1Char('%'), QStringLiteral("\\%"));
        escaped.replace(QLatin1Char('_'), QStringLiteral("\\_"));
        const QByteArray pat = (QLatin1Char('%') + escaped + QLatin1Char('%')).toUtf8();
        sqlite3_bind_text(stmt, 3, pat.constData(), pat.size(), SQLITE_TRANSIENT);
    }

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        items.append(readRow(stmt));
    }
    sqlite3_finalize(stmt);
    return items;
}

QList<MediaItem> Database::oldestNonFavoriteMedia() const
{
    QMutexLocker locker(&m_mutex);
    QList<MediaItem> items;
    if (!m_db) {
        return items;
    }

    const char* sql =
        "SELECT id, file_path, file_name, media_type, game_name, window_title, "
        "thumbnail_path, created_at_ms, duration_ms, file_size_bytes, width, height, favorite, tags, title, audio_programs, deleted_at_ms "
        "FROM media_items WHERE favorite = 0 AND deleted_at_ms = 0 ORDER BY created_at_ms ASC, id ASC;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return items;
    }

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        items.append(readRow(stmt));
    }
    sqlite3_finalize(stmt);
    return items;
}

QList<MediaItem> Database::trashedMedia() const
{
    MediaQuery query;
    query.trashed = true;
    QList<MediaItem> items = queryMedia(query);
    std::stable_sort(items.begin(), items.end(), [](const MediaItem& a, const MediaItem& b) { return a.deletedAtMs < b.deletedAtMs; });
    return items;
}

QStringList Database::distinctGames() const
{
    QMutexLocker locker(&m_mutex);
    QStringList games;
    if (!m_db) {
        return games;
    }

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db,
            "SELECT DISTINCT game_name FROM media_items WHERE game_name <> '' AND deleted_at_ms = 0 ORDER BY game_name COLLATE NOCASE ASC;", -1, &stmt, nullptr) != SQLITE_OK) {
        return games;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* txt = sqlite3_column_text(stmt, 0);
        if (txt) {
            games.append(QString::fromUtf8(reinterpret_cast<const char*>(txt)));
        }
    }
    sqlite3_finalize(stmt);
    return games;
}

Database::LibraryStats Database::libraryStats() const
{
    QMutexLocker locker(&m_mutex);
    LibraryStats stats;
    if (!m_db) {
        return stats;
    }
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, "SELECT COUNT(*), COALESCE(SUM(file_size_bytes), 0) FROM media_items WHERE deleted_at_ms = 0;", -1, &stmt, nullptr) != SQLITE_OK) {
        return stats;
    }
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        stats.count = sqlite3_column_int(stmt, 0);
        stats.totalSizeBytes = sqlite3_column_int64(stmt, 1);
    }
    sqlite3_finalize(stmt);
    return stats;
}

int Database::totalCount() const
{
    return libraryStats().count;
}

qint64 Database::totalSizeBytes() const
{
    return libraryStats().totalSizeBytes;
}

// Deleted files the library does not know, because it was lost or started over, would take up space unseen.
void Database::adoptTrash(const QString& outputDir, bool subfolderByGame)
{
    const QDir root(outputDir);
    QStringList folders{root.absolutePath()};
    for (const QFileInfo& dir : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        folders.append(dir.absoluteFilePath());
    }
    for (const QString& folder : std::as_const(folders)) {
        const QDir trash(folder + QLatin1Char('/') + QLatin1String(file_trash::kFolder));
        if (!trash.exists() || QFileInfo(trash.path()).isSymLink()) {
            continue;
        }
        for (const QFileInfo& file : trash.entryInfoList(QDir::Files | QDir::NoSymLinks)) {
            if (!file_trash::isMediaFile(file.filePath()) || getByPath(file.absoluteFilePath())) {
                continue;
            }
            const QFileInfo original(file_trash::originalPath(file.absoluteFilePath()));
            MediaItem item;
            item.filePath = file.absoluteFilePath();
            item.mediaType = inferMediaType(original);
            item.gameName = inferGameName(original, root, subfolderByGame);
            item.createdAtMs = file.lastModified().toMSecsSinceEpoch();
            item.fileSizeBytes = file.size();
            if (const qint64 id = upsertMedia(item); id > 0) {
                setTrashed(id, item.filePath, QDateTime::currentMSecsSinceEpoch());
            }
        }
    }
}

int Database::scanDirectory(const QString& outputDir, bool subfolderByGame, bool onlyOwnFiles, const std::atomic_bool* cancel)
{
    if (outputDir.isEmpty()) {
        return 0;
    }
    const QDir rootDir(outputDir);
    if (!rootDir.exists()) {
        return 0;
    }
    adoptTrash(outputDir, subfolderByGame);

    QHash<QString, QPair<qint64, qint64>> existing;
    {
        QMutexLocker locker(&m_mutex);
        if (!m_db) {
            return 0;
        }
        sqlite3_stmt* metaStmt = nullptr;
        if (sqlite3_prepare_v2(m_db, "SELECT file_path, id, file_size_bytes FROM media_items;", -1, &metaStmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(metaStmt) == SQLITE_ROW) {
                const unsigned char* txt = sqlite3_column_text(metaStmt, 0);
                if (txt) {
                    existing.insert(
                        QString::fromUtf8(reinterpret_cast<const char*>(txt)),
                        qMakePair(sqlite3_column_int64(metaStmt, 1), sqlite3_column_int64(metaStmt, 2)));
                }
            }
            sqlite3_finalize(metaStmt);
        }
    }

    const QStringList filters{
        QStringLiteral("*.mp4"),
        QStringLiteral("*.mkv"),
        QStringLiteral("*.png"),
        QStringLiteral("*.webp"),
        QStringLiteral("*.jpg"),
        QStringLiteral("*.jpeg"),
        QStringLiteral("*.gif"),
    };

    QList<MediaItem> pendingItems;
    QList<QPair<qint64, qint64>> resized;
    QDirIterator it(outputDir, filters, QDir::Files | QDir::Readable,
                    onlyOwnFiles ? QDirIterator::NoIteratorFlags : QDirIterator::Subdirectories);
    const auto inTrash = [](const QString& path) {
        return path.contains(QLatin1Char('/') + QLatin1String(file_trash::kFolder) + QLatin1Char('/')) ||
            path.contains(QLatin1Char('/') + QLatin1String(file_trash::kOldFolder) + QLatin1Char('/'));
    };
    while (it.hasNext()) {
        if (cancel && cancel->load()) {
            return 0;
        }
        const QString filePath = it.next();
        if (filePath.contains(QStringLiteral("/.thumbs/")) ||
            filePath.contains(QStringLiteral("\\.thumbs\\")) ||
            inTrash(filePath)) {
            continue;
        }

        const QFileInfo info(filePath);
        if (onlyOwnFiles && !file_trash::hasOwnName(filePath)) {
            continue;
        }
        const QString absPath = info.absoluteFilePath();
        const qint64 fileSize = info.size();
        if (fileSize <= 0) {
            continue;
        }

        const auto found = existing.constFind(absPath);
        if (found != existing.constEnd()) {
            if (found->second != fileSize) {
                resized.append(qMakePair(found->first, fileSize));
            }
            continue;
        }

        const QString mediaType = inferMediaType(info);

        MediaItem item;
        item.filePath = absPath;
        item.fileName = info.fileName();
        item.mediaType = mediaType;
        item.gameName = inferGameName(info, rootDir, subfolderByGame);
        item.createdAtMs = info.lastModified().toMSecsSinceEpoch();
        item.fileSizeBytes = fileSize;

        const QString ext = info.suffix().toLower();
        if (ext != QStringLiteral("mp4") && ext != QStringLiteral("mkv")) {
            QImageReader reader(item.filePath);
            const QSize sz = reader.size();
            if (sz.isValid()) {
                item.width = sz.width();
                item.height = sz.height();
            }
        }

        pendingItems.append(std::move(item));
    }

    if (pendingItems.isEmpty() && resized.isEmpty()) {
        return 0;
    }

    QMutexLocker locker(&m_mutex);
    if (!m_db) {
        return 0;
    }

    Transaction transaction(m_db);
    if (!transaction.isOpen()) {
        return 0;
    }
    const QByteArray sqlUtf8 = QByteArray(kUpsertMediaSqlBody) + ";";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, sqlUtf8.constData(), -1, &stmt, nullptr) != SQLITE_OK) {
        qWarning("Database: scanDirectory prepare failed: %s", sqlite3_errmsg(m_db));
        return 0;
    }

    int indexed = 0;
    for (const MediaItem& item : pendingItems) {
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
        bindUpsertStatement(stmt, item);
        if (sqlite3_step(stmt) == SQLITE_DONE) {
            ++indexed;
        }
    }
    sqlite3_finalize(stmt);

    if (!resized.isEmpty() &&
        sqlite3_prepare_v2(m_db,
            "UPDATE media_items SET file_size_bytes = ?1, duration_ms = 0 WHERE id = ?2;", -1, &stmt, nullptr) == SQLITE_OK) {
        for (const auto& [id, size] : resized) {
            sqlite3_reset(stmt);
            sqlite3_bind_int64(stmt, 1, size);
            sqlite3_bind_int64(stmt, 2, id);
            if (sqlite3_step(stmt) == SQLITE_DONE) {
                ++indexed;
            }
        }
        sqlite3_finalize(stmt);
    }
    return transaction.commit() ? indexed : 0;
}

void Database::rememberMounts(const QStringList& mountRoots)
{
    QMutexLocker locker(&m_mutex);
    if (!m_db) {
        return;
    }
    for (const QString& root : mountRoots) {
        if (root.isEmpty() || QDir(root).isRoot() || m_knownMounts.contains(root)) {
            continue;
        }
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(m_db, "INSERT OR IGNORE INTO known_mounts (root_path) VALUES (?1);", -1, &stmt, nullptr) != SQLITE_OK) {
            return;
        }
        const QByteArray utf8 = root.toUtf8();
        sqlite3_bind_text(stmt, 1, utf8.constData(), utf8.size(), SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_DONE) {
            m_knownMounts.append(root);
        }
        sqlite3_finalize(stmt);
    }
}

int Database::pruneMissingFiles(const std::atomic_bool* cancel)
{
    struct Row {
        qint64 id;
        QString path;
        QString thumbnail;
    };
    QList<Row> rows;
    {
        QMutexLocker locker(&m_mutex);
        if (!m_db) {
            return 0;
        }
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(m_db, "SELECT id, file_path, thumbnail_path FROM media_items;", -1, &stmt, nullptr) != SQLITE_OK) {
            return 0;
        }
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            rows.append({sqlite3_column_int64(stmt, 0),
                         QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1))),
                         QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2)))});
        }
        sqlite3_finalize(stmt);
    }

    QList<Row> missing;
    QSet<QString> liveDirs;
    for (const Row& row : std::as_const(rows)) {
        if (cancel && cancel->load()) {
            return 0;
        }
        if (QFileInfo::exists(row.path)) {
            liveDirs.insert(QFileInfo(row.path).absolutePath());
        } else {
            missing.append(row);
        }
    }

    QStringList liveMounts;
    for (const QString& dir : std::as_const(liveDirs)) {
        liveMounts.append(QStorageInfo(dir).rootPath());
    }
    rememberMounts(liveMounts);

    QStringList knownMounts;
    {
        QMutexLocker locker(&m_mutex);
        knownMounts = m_knownMounts;
    }
    QHash<QString, QString> mountOfDir;
    QList<qint64> missingIds;
    for (const Row& row : std::as_const(missing)) {
        const QString dir = nearestExistingDir(row.path);
        auto mount = mountOfDir.constFind(dir);
        if (mount == mountOfDir.constEnd()) {
            mount = mountOfDir.insert(dir, QStorageInfo(dir).rootPath());
        }
        if (isOnDetachedVolume(row.path, *mount, knownMounts)) {
            continue;
        }
        // Moved to the trash or back in the meantime.
        if (const auto now = getById(row.id); !now || now->filePath != row.path) {
            continue;
        }
        missingIds.append(row.id);
        if (!row.thumbnail.isEmpty()) {
            QFile::remove(row.thumbnail);
        }
    }
    return deleteMediaBatch(missingIds);
}

QSet<qint64> Database::allMediaIds() const
{
    QMutexLocker locker(&m_mutex);
    QSet<qint64> ids;
    sqlite3_stmt* stmt = nullptr;
    if (!m_db || sqlite3_prepare_v2(m_db, "SELECT id FROM media_items;", -1, &stmt, nullptr) != SQLITE_OK) {
        return ids;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ids.insert(sqlite3_column_int64(stmt, 0));
    }
    sqlite3_finalize(stmt);
    return ids;
}

qint64 Database::addBookmark(qint64 mediaId, qint64 timestampMs, const QString& label)
{
    QMutexLocker locker(&m_mutex);
    if (!m_db || mediaId <= 0 || timestampMs < 0) {
        return 0;
    }

    const char* sql =
        "INSERT INTO bookmarks (media_id, timestamp_ms, label, created_at_ms) "
        "VALUES (?1, ?2, ?3, ?4) RETURNING id;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return 0;
    }

    const QByteArray labelUtf8 = label.toUtf8();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    sqlite3_bind_int64(stmt, 1, mediaId);
    sqlite3_bind_int64(stmt, 2, timestampMs);
    sqlite3_bind_text(stmt, 3, labelUtf8.constData(), labelUtf8.size(), SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 4, nowMs);

    qint64 id = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        id = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return id;
}

bool Database::deleteBookmark(qint64 bookmarkId)
{
    QMutexLocker locker(&m_mutex);
    if (!m_db || bookmarkId <= 0) {
        return false;
    }

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, "DELETE FROM bookmarks WHERE id = ?1;", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int64(stmt, 1, bookmarkId);
    const bool ok = (sqlite3_step(stmt) == SQLITE_DONE) && (sqlite3_changes(m_db) > 0);
    sqlite3_finalize(stmt);
    return ok;
}

int Database::clearBookmarks(qint64 mediaId)
{
    QMutexLocker locker(&m_mutex);
    sqlite3_stmt* stmt = nullptr;
    if (!m_db || sqlite3_prepare_v2(m_db, "DELETE FROM bookmarks WHERE media_id = ?1;", -1, &stmt, nullptr) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_int64(stmt, 1, mediaId);
    const int removed = sqlite3_step(stmt) == SQLITE_DONE ? sqlite3_changes(m_db) : 0;
    sqlite3_finalize(stmt);
    return removed;
}

QList<BookmarkItem> Database::bookmarksForMedia(qint64 mediaId) const
{
    QMutexLocker locker(&m_mutex);
    QList<BookmarkItem> items;
    if (!m_db || mediaId <= 0) {
        return items;
    }

    const char* sql =
        "SELECT id, media_id, timestamp_ms, label, created_at_ms "
        "FROM bookmarks WHERE media_id = ?1 ORDER BY timestamp_ms ASC, id ASC;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return items;
    }
    sqlite3_bind_int64(stmt, 1, mediaId);

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        BookmarkItem bm;
        bm.id = sqlite3_column_int64(stmt, 0);
        bm.mediaId = sqlite3_column_int64(stmt, 1);
        bm.timestampMs = sqlite3_column_int64(stmt, 2);
        const unsigned char* txt = sqlite3_column_text(stmt, 3);
        bm.label = txt ? QString::fromUtf8(reinterpret_cast<const char*>(txt)) : QString();
        bm.createdAtMs = sqlite3_column_int64(stmt, 4);
        items.append(bm);
    }
    sqlite3_finalize(stmt);
    return items;
}

}
