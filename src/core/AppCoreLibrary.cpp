#include "core/AppCore.h"
#include "capture/ScreenshotService.h"
#include "core/ConfigManager.h"
#include "editor/ExportQueue.h"
#include "editor/MediaEditorController.h"
#include "library/Database.h"
#include "library/FileTrash.h"
#include "library/ClipMedia.h"
#include "library/GameNames.h"
#include "library/LibraryModel.h"
#include "library/Thumbnailer.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QScreen>
#include <QStandardPaths>

#include <spdlog/spdlog.h>
#include <algorithm>

namespace fragman {

void AppCore::setupLibrarySubsystem()
{
    QString dbPath = m_options.databasePath;
    if (dbPath.isEmpty()) {
        if (!m_options.configFilePath.isEmpty()) {
            dbPath = QDir(QFileInfo(m_options.configFilePath).absolutePath()).filePath(QStringLiteral("library.db"));
        } else {
            QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
            if (dataDir.isEmpty()) {
                dataDir = QDir::homePath() + QStringLiteral("/.local/share/Fragman");
            }
            dbPath = QDir(dataDir).filePath(QStringLiteral("library.db"));
        }
    }

    QString thumbDir = m_options.thumbnailCacheDir;
    if (thumbDir.isEmpty()) {
        if (!m_options.configFilePath.isEmpty()) {
            thumbDir = QDir(QFileInfo(m_options.configFilePath).absolutePath()).filePath(QStringLiteral("thumbnails"));
        } else {
            QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
            if (cacheDir.isEmpty()) {
                cacheDir = QDir::homePath() + QStringLiteral("/.cache/Fragman");
            }
            thumbDir = QDir(cacheDir).filePath(QStringLiteral("thumbnails"));
        }
    }

    m_database = std::make_unique<Database>();
    if (!m_database->open(dbPath) && m_logger) {
        m_logger->error("Failed to open SQLite catalog at '{}'.", dbPath.toStdString());
    }

    m_thumbnailer = std::make_unique<Thumbnailer>(thumbDir, this);
    m_libraryModel = std::make_unique<LibraryModel>(m_database.get(), m_thumbnailer.get(), this);
    m_clipModel = std::make_unique<LibraryModel>(m_database.get(), m_thumbnailer.get(), this);
    m_clipModel->setTypeFilter(QStringLiteral("video"));
    m_clipModel->follow(m_libraryModel.get());
    m_shotModel = std::make_unique<LibraryModel>(m_database.get(), m_thumbnailer.get(), this);
    m_shotModel->setTypeFilter(QStringLiteral("screenshot"));
    m_shotModel->follow(m_libraryModel.get());
    m_editorController = std::make_unique<MediaEditorController>(
        m_database.get(), m_libraryModel.get(), m_thumbnailer.get(), m_config.get(), this);
    m_exportQueue = std::make_unique<ExportQueue>(
        m_database.get(), m_libraryModel.get(), m_thumbnailer.get(), m_config.get(), this);

    if (m_primaryGpuEncoderLabel == QStringLiteral("NVENC")) {
        m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_nvenc"));
    } else if (m_primaryGpuEncoderLabel == QStringLiteral("AMF")) {
        m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_amf"));
    } else if (m_primaryGpuEncoderLabel == QStringLiteral("QSV")) {
        m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_qsv"));
    } else if (m_primaryGpuEncoderLabel == QStringLiteral("VAAPI")) {
        m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_vaapi"));
    }

    connect(m_exportQueue.get(), &ExportQueue::jobCompleted, this, [this](int jobId, const QString&) {
        enforceStorageQuota();
        refreshSystemMetrics();
        showOsdNotification(
            m_clipMedia && m_clipMedia->ownsJob(jobId) ? tr("Klip panoya kopyalandı") : tr("Dışa aktarma tamamlandı"),
            QString(),
            QStringLiteral("success"));
    });
    connect(m_exportQueue.get(), &ExportQueue::jobFailed, this, [this](int, const QString& err) {
        showOsdNotification(tr("Dışa aktarma hatası"), err, QStringLiteral("error"));
    });
    m_clipMedia = std::make_unique<ClipMedia>(
        m_database.get(), m_exportQueue.get(), m_libraryModel.get(),
        QFileInfo(thumbDir).dir().filePath(QStringLiteral("waveforms")), this);

    connect(m_clipMedia.get(), &ClipMedia::copySaveFailed, this, [this](qint64) {
        showOsdNotification(tr("Masaüstüne kaydedilemedi"), QString(), QStringLiteral("error"));
    });

    if (m_options.scanLibraryOnStartup && m_config && m_database->isOpen()) {
        scanLibraryFolders();
        m_database->pruneMissingFiles();
    }
    m_libraryModel->reload();
    enforceStorageQuota();
    if (m_database && m_database->isOpen()) {
        m_database->shrinkMemory(true);
    }
}

int AppCore::eraseOldTrash()
{
    if (!m_database || !m_database->isOpen()) {
        return 0;
    }
    const qint64 limit = QDateTime::currentMSecsSinceEpoch() - LibraryModel::kTrashDays * 24LL * 60 * 60 * 1000;
    QList<qint64> erased;
    for (const MediaItem& item : m_database->trashedMedia()) {
        // Files on a drive that is not connected are left for later.
        if (item.deletedAtMs < limit && QFileInfo::exists(item.filePath) && file_trash::erase(item.filePath)) {
            QFile::remove(item.thumbnailPath);
            erased.append(item.id);
        }
    }
    if (m_database->deleteMediaBatch(erased) > 0 && m_libraryModel) {
        m_libraryModel->reload();
    }
    return static_cast<int>(erased.size());
}

int AppCore::enforceStorageQuota()
{
    eraseOldTrash();
    if (!m_config || !m_config->quotaEnabled() || m_config->quotaMaxGb() <= 0) {
        return 0;
    }
    const qint64 maxBytes = static_cast<qint64>(m_config->quotaMaxGb()) * 1024LL * 1024LL * 1024LL;
    return enforceStorageQuotaBytes(maxBytes);
}

int AppCore::enforceStorageQuotaBytes(qint64 maxBytes)
{
    if (!m_database || !m_database->isOpen() || maxBytes <= 0) {
        return 0;
    }

    const QList<MediaItem> trashed = m_database->trashedMedia();
    qint64 totalBytes = m_database->totalSizeBytes();
    for (const MediaItem& item : trashed) {
        totalBytes += QFileInfo::exists(item.filePath) ? item.fileSizeBytes : 0;
    }
    if (totalBytes <= maxBytes) {
        return 0;
    }

    const QList<MediaItem> candidates = m_database->oldestNonFavoriteMedia();
    QSet<qint64> missing;
    for (const MediaItem& item : candidates) {
        if (!QFileInfo::exists(item.filePath)) {
            missing.insert(item.id);
            totalBytes -= std::max<qint64>(0, item.fileSizeBytes);
        }
    }
    MediaQuery favorites;
    favorites.typeFilter = QStringLiteral("favorites");
    for (const MediaItem& item : m_database->queryMedia(favorites)) {
        if (!QFileInfo::exists(item.filePath)) {
            totalBytes -= std::max<qint64>(0, item.fileSizeBytes);
        }
    }

    QList<qint64> erased;
    for (const MediaItem& item : trashed) {
        if (totalBytes <= maxBytes) {
            break;
        }
        if (QFileInfo::exists(item.filePath) && file_trash::erase(item.filePath)) {
            QFile::remove(item.thumbnailPath);
            erased.append(item.id);
            totalBytes -= item.fileSizeBytes;
        }
    }
    if (m_database->deleteMediaBatch(erased) > 0 && m_libraryModel) {
        m_libraryModel->reload();
    }

    QList<qint64> idsToDelete;
    for (const MediaItem& item : candidates) {
        if (totalBytes <= maxBytes) {
            break;
        }
        if (missing.contains(item.id)) {
            continue;
        }
        if (!file_trash::discard(item.filePath)) {
            if (m_logger) {
                m_logger->warn("Folder quota could not delete '{}'.", item.filePath.toStdString());
            }
            continue;
        }
        if (m_thumbnailer) {
            m_thumbnailer->discard(item.id);
        }
        if (!item.thumbnailPath.isEmpty()) {
            QFile::remove(item.thumbnailPath);
        }
        idsToDelete.append(item.id);
        totalBytes -= std::max<qint64>(0, item.fileSizeBytes);
    }

    if (idsToDelete.isEmpty()) {
        return 0;
    }

    const int removed = m_database->deleteMediaBatch(idsToDelete);
    if (removed > 0) {
        if (m_libraryModel) {
            m_libraryModel->reload();
        }
        refreshSystemMetrics();
        if (m_logger) {
            m_logger->info("Folder quota pruned {} non-favorite items (target <= {} bytes).", removed, maxBytes);
        }
    }
    return removed;
}

bool AppCore::recordCapturedScreenshot(
    const QString& filePath,
    const QString& gameName,
    const QString& windowTitle,
    int width,
    int height,
    qint64 fileSizeBytes)
{
    if (!m_database || !m_database->isOpen()) {
        return false;
    }

    MediaItem item;
    item.filePath = filePath;
    item.fileName = QFileInfo(filePath).fileName();
    item.mediaType = QStringLiteral("screenshot");
    item.gameName = game_names::fromWindow(gameName, windowTitle, false);
    if (item.gameName.isEmpty()) {
        item.gameName = game_names::fromProcess(gameName);
    }
    item.windowTitle = windowTitle;
    item.createdAtMs = QDateTime::currentMSecsSinceEpoch();
    item.fileSizeBytes = fileSizeBytes;
    item.width = width;
    item.height = height;

    const qint64 id = m_database->upsertMedia(item);
    if (id <= 0) {
        return false;
    }

    if (m_thumbnailer) {
        m_thumbnailer->requestThumbnail(id, filePath, item.mediaType);
    }
    if (m_libraryModel) {
        m_libraryModel->reload();
    }
    enforceStorageQuota();
    emit screenshotSaved(filePath);
    return true;
}

bool AppCore::captureFullscreenScreenshot()
{
    if (!m_screenshotService) {
        return false;
    }

    const ScreenshotService::CaptureResult res = m_screenshotService->captureFullscreen();
    if (!res.ok) {
        if (m_logger && !res.cancelled) {
            m_logger->warn("Fullscreen screenshot failed: {}", res.errorMessage.toStdString());
        }
        return false;
    }

    recordCapturedScreenshot(res.filePath, res.gameName, res.windowTitle, res.width, res.height, res.fileSizeBytes);
    refreshSystemMetrics();
    if (!m_config || m_config->osdOnScreenshot()) {
        showOsdNotification(
            tr("Ekran görüntüsü kaydedildi"),
            QString(),
            QStringLiteral("screenshot"));
    }
    if (m_logger) {
        m_logger->info("Fullscreen screenshot saved ({}x{}) -> '{}'.",
                       res.width, res.height, res.filePath.toStdString());
    }
    return true;
}

bool AppCore::captureRegionScreenshot()
{
    if (!m_screenshotService) {
        return false;
    }

    const ScreenshotService::CaptureResult res = m_screenshotService->captureRegion();
    if (!res.ok) {
        if (m_logger && !res.cancelled) {
            m_logger->warn("Region screenshot failed: {}", res.errorMessage.toStdString());
        }
        return false;
    }

    recordCapturedScreenshot(res.filePath, res.gameName, res.windowTitle, res.width, res.height, res.fileSizeBytes);
    refreshSystemMetrics();
    if (!m_config || m_config->osdOnScreenshot()) {
        showOsdNotification(
            tr("Seçili alan kaydedildi"),
            QString(),
            QStringLiteral("screenshot"));
    }
    if (m_logger) {
        m_logger->info("Region screenshot saved ({}x{}) -> '{}'.",
                       res.width, res.height, res.filePath.toStdString());
    }
    return true;
}

void AppCore::scanLibraryFolders()
{
    m_database->scanDirectory(m_config->outputDirectory(), m_config->subfolderByGame());
    for (const QString& folder : m_config->gameFolders()) {
        // May hold files of the user as well, which the storage limit must never reach.
        m_database->scanDirectory(folder, false, true);
    }
}

void AppCore::rescanLibrary()
{
    if (!m_database || !m_database->isOpen() || !m_config) {
        return;
    }
    scanLibraryFolders();
    m_database->pruneMissingFiles();
    applyReplayGames();
    if (m_libraryModel) {
        m_libraryModel->reload();
    }
    refreshSystemMetrics();
}

void AppCore::applyReplayGames()
{
    constexpr qint64 kKeepMs = 120000;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_savedReplays.rbegin(); it != m_savedReplays.rend(); ++it) {
        // Once is enough, the game may be changed by hand afterwards.
        if (!it->path.isEmpty() && !it->game.isEmpty() && m_database->setGameOfFile(it->path, it->game)) {
            it->path.clear();
        }
        m_database->assignAudioPrograms(it->sinceMs, it->sinceMs + kKeepMs, it->audioPrograms);
    }
    m_savedReplays.removeIf([now](const SavedReplay& saved) { return now - saved.sinceMs > kKeepMs; });
}

}
