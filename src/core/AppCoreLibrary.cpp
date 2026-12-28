#include "core/AppCore.h"
#include "core/WindowKeys.h"
#include "capture/Markup.h"
#include "capture/ScreenshotService.h"
#include "core/ConfigManager.h"
#ifdef __linux__
#include "core/LayerShell.h"
#endif
#include "editor/ExportQueue.h"
#include "editor/MediaEditorController.h"
#include "library/Database.h"
#include "library/FileTrash.h"
#include "library/ClipMedia.h"
#include "library/GameNames.h"
#include "library/LibraryModel.h"
#include "library/Thumbnailer.h"

#include <QQuickWindow>
#include <QQuickImageProvider>
#include <QQmlContext>
#include <QQmlApplicationEngine>
#include <QGuiApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QPointer>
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

    for (const LibraryModel* model : {m_libraryModel.get(), m_clipModel.get(), m_shotModel.get()}) {
        connect(model, &LibraryModel::removeFailed, this, [this]() {
            showOsdNotification(tr("Silinemedi"), tr("Dosya başka bir uygulamada açık olabilir"), QStringLiteral("error"));
        });
        connect(model, &LibraryModel::restoreFailed, this, [this]() {
            showOsdNotification(tr("Geri yüklenemedi"), QString(), QStringLiteral("error"));
        });
    }

    m_libraryModel->reload();
    if (m_options.scanLibraryOnStartup) {
        startLibraryScan();
    } else {
        enforceStorageQuota();
    }
    if (m_database && m_database->isOpen()) {
        m_database->shrinkMemory(true);
    }
}

namespace {

// The names a template makes. Empty when it has neither date nor time, any file could match then.
QRegularExpression namesFrom(const QString& nameTemplate)
{
    if (!nameTemplate.contains(QStringLiteral("{date}")) && !nameTemplate.contains(QStringLiteral("{time}"))) {
        return {};
    }
    QString pattern = QRegularExpression::escape(nameTemplate);
    pattern.replace(QRegularExpression::escape(QStringLiteral("{game}")), QStringLiteral(".+"));
    pattern.replace(QRegularExpression::escape(QStringLiteral("{date}")), QStringLiteral("\\d{4}-\\d{2}-\\d{2}"));
    pattern.replace(QRegularExpression::escape(QStringLiteral("{time}")), QStringLiteral("\\d{2}-\\d{2}-\\d{2}"));
    return QRegularExpression(QLatin1Char('^') + pattern);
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
        if (item.deletedAtMs < limit && file_trash::mayExpire(item.filePath) &&
            QFileInfo::exists(item.filePath) && file_trash::erase(item.filePath)) {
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

    // Only what Fragman saved to its own folder counts, everything else there belongs to the user.
    const QString root = QDir(m_config ? m_config->outputDirectory() : QString()).absolutePath() + QLatin1Char('/');
    const QRegularExpression named = m_config ? namesFrom(m_config->filenameTemplate()) : QRegularExpression();
    const auto isOurs = [&](const QString& path) {
        return QDir::cleanPath(path).startsWith(root) && file_trash::isMediaFile(path) &&
            (file_trash::hasOwnName(path) ||
             (!named.pattern().isEmpty() && named.match(QFileInfo(path).completeBaseName()).hasMatch()));
    };
    QList<MediaItem> trashed = m_database->trashedMedia();
    trashed.removeIf([&](const MediaItem& item) {
        return !file_trash::mayExpire(item.filePath) || !isOurs(file_trash::originalPath(item.filePath));
    });
    QList<MediaItem> candidates = m_database->oldestNonFavoriteMedia();
    candidates.removeIf([&](const MediaItem& item) { return !isOurs(item.filePath); });
    MediaQuery favoritesQuery;
    favoritesQuery.typeFilter = QStringLiteral("favorites");
    QList<MediaItem> favorites = m_database->queryMedia(favoritesQuery);
    favorites.removeIf([&](const MediaItem& item) { return !isOurs(item.filePath); });

    qint64 totalBytes = 0;
    for (const QList<MediaItem>* list : {&trashed, &candidates, &favorites}) {
        for (const MediaItem& item : *list) {
            totalBytes += std::max<qint64>(0, item.fileSizeBytes);
        }
    }
    if (totalBytes <= maxBytes) {
        return 0;
    }
    // Files on a drive that is not connected take up no space here.
    for (QList<MediaItem>* list : {&trashed, &candidates, &favorites}) {
        list->removeIf([&totalBytes](const MediaItem& item) {
            if (QFileInfo::exists(item.filePath)) {
                return false;
            }
            totalBytes -= std::max<qint64>(0, item.fileSizeBytes);
            return true;
        });
    }

    QList<qint64> erased;
    for (const MediaItem& item : std::as_const(trashed)) {
        if (totalBytes <= maxBytes) {
            break;
        }
        if (file_trash::erase(item.filePath)) {
            QFile::remove(item.thumbnailPath);
            erased.append(item.id);
            totalBytes -= item.fileSizeBytes;
        }
    }
    if (m_database->deleteMediaBatch(erased) > 0 && m_libraryModel) {
        m_libraryModel->reload();
    }

    QList<qint64> idsToDelete;
    for (const MediaItem& item : std::as_const(candidates)) {
        if (totalBytes <= maxBytes) {
            break;
        }
        // The trash of the system would keep the space in use.
        if (!file_trash::erase(item.filePath)) {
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
        if (!res.cancelled) {
            showOsdNotification(tr("Ekran görüntüsü alınamadı"), QString(), QStringLiteral("error"));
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
        if (!res.cancelled) {
            showOsdNotification(tr("Ekran görüntüsü alınamadı"), QString(), QStringLiteral("error"));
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

namespace {

bool coverScreen(QWindow* window, QScreen* screen)
{
#ifdef __linux__
    return layer_shell::cover(window, screen);
#else
    Q_UNUSED(window);
    Q_UNUSED(screen);
    return false;
#endif
}

class ShotProvider final : public QQuickImageProvider {
public:
    explicit ShotProvider(QImage image)
        : QQuickImageProvider(QQuickImageProvider::Image)
        , m_image(std::move(image))
    {
    }

    QImage requestImage(const QString&, QSize* size, const QSize& wanted) override
    {
        if (size) {
            *size = m_image.size();
        }
        if (wanted.isEmpty() || QRect(QPoint(), wanted).contains(m_image.rect())) {
            return m_image;
        }
        return m_image.scaled(wanted, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

private:
    QImage m_image;
};

}

bool AppCore::editScreenshot()
{
    if (!m_screenshotService || !m_windowKeys) {
        return false;
    }
    if (m_shotEngine) {
        if (auto* open = qobject_cast<QQuickWindow*>(m_shotEngine->rootObjects().value(0))) {
            open->raise();
            open->requestActivate();
        }
        return false;
    }
    if (m_screenshotService->busy()) {
        return false;
    }
    const ScreenshotService::EditShot shot = m_screenshotService->grabForEditing();
    if (shot.cancelled) {
        return false;
    }
    const QPointer<QScreen> screen = shot.screen;
    m_shot = shot.image;
    if (m_shot.isNull() || !screen) {
        if (m_logger) {
            m_logger->warn("No picture for editing.");
        }
        showOsdNotification(tr("Ekran görüntüsü alınamadı"), QString(), QStringLiteral("error"));
        return false;
    }

    auto engine = std::make_unique<QQmlApplicationEngine>();
    for (QObject* object : std::initializer_list<QObject*>{this, m_config.get(), m_windowKeys.get()}) {
        QJSEngine::setObjectOwnership(object, QJSEngine::CppOwnership);
    }
    engine->rootContext()->setContextProperty(QStringLiteral("appCore"), this);
    engine->rootContext()->setContextProperty(QStringLiteral("configManager"), m_config.get());
    engine->rootContext()->setContextProperty(QStringLiteral("windowKeys"), m_windowKeys.get());
    engine->addImageProvider(QStringLiteral("shot"), new ShotProvider(m_shot));
    engine->setInitialProperties({{QStringLiteral("shotSize"), m_shot.size()}});
    engine->loadFromModule(QStringLiteral("Fragman.UI"), QStringLiteral("ShotEditor"));
    auto* window = qobject_cast<QQuickWindow*>(engine->rootObjects().value(0));
    if (!window) {
        if (m_logger) {
            m_logger->error("Failed to load the screenshot editor.");
        }
        m_shot = {};
        return false;
    }
    m_shotEngine = std::move(engine);
    window->setIcon(m_appIcon);
    if (coverScreen(window, screen)) {
        window->show();
    } else {
        window->setScreen(screen);
        window->setGeometry(screen->geometry());
        window->showFullScreen();
    }
    window->raise();
    window->requestActivate();
    return true;
}

void AppCore::finishScreenshotEdit(const QVariantList& strokes, bool save)
{
    if (!m_shotEngine || m_shot.isNull()) {
        return;
    }
    QImage image = m_shot;
    if (!strokes.isEmpty()) {
        markup::paint(image, strokes);
    }
    const bool notify = !m_config || m_config->osdOnScreenshot();
    if (!save) {
        ScreenshotService::copyImage(image);
        closeScreenshotEdit();
        if (notify) {
            showOsdNotification(tr("Ekran görüntüsü kopyalandı"), QString(), QStringLiteral("screenshot"));
        }
        return;
    }
    const ScreenshotService::CaptureResult res = m_screenshotService->saveEdited(image);
    if (!res.ok) {
        // The drawing stays open, so it can still be copied.
        if (m_logger) {
            m_logger->warn("Edited screenshot failed: {}", res.errorMessage.toStdString());
        }
        showOsdNotification(tr("Ekran görüntüsü kaydedilemedi"), QString(), QStringLiteral("error"));
        return;
    }
    closeScreenshotEdit();
    recordCapturedScreenshot(res.filePath, res.gameName, res.windowTitle, res.width, res.height, res.fileSizeBytes);
    refreshSystemMetrics();
    if (notify) {
        showOsdNotification(tr("Ekran görüntüsü kaydedildi"), QString(), QStringLiteral("screenshot"));
    }
}

void AppCore::closeScreenshotEdit()
{
    m_shot = {};
    if (!m_shotEngine) {
        return;
    }
    if (auto* window = qobject_cast<QQuickWindow*>(m_shotEngine->rootObjects().value(0))) {
        window->hide();
    }
    // Called from inside the window.
    m_shotEngine.release()->deleteLater();
}

void AppCore::startLibraryScan()
{
    if (m_shuttingDown || !m_database || !m_database->isOpen() || !m_config) {
        return;
    }
    if (m_scanRunning) {
        m_scanAgain = true;
        return;
    }
    m_scanRunning = true;
    m_scanAgain = false;
    m_scanThread = std::thread([this, output = m_config->outputDirectory(), byGame = m_config->subfolderByGame(),
                                folders = m_config->gameFolders()]() {
        m_database->scanDirectory(output, byGame, false, &m_scanCancel);
        for (const QString& folder : folders) {
            // May hold files of the user as well, which the storage limit must never reach.
            m_database->scanDirectory(folder, false, true, &m_scanCancel);
        }
        m_database->pruneMissingFiles(&m_scanCancel);
        QMetaObject::invokeMethod(this, &AppCore::finishLibraryScan, Qt::QueuedConnection);
    });
}

void AppCore::finishLibraryScan()
{
    if (!m_scanThread.joinable()) {
        return;
    }
    m_scanThread.join();
    m_scanRunning = false;
    if (m_shuttingDown || !m_database || !m_database->isOpen()) {
        return;
    }
    applyReplayGames();
    if (m_libraryModel) {
        m_libraryModel->reload();
    }
    enforceStorageQuota();
    refreshSystemMetrics();
    if (m_scanAgain) {
        startLibraryScan();
    }
}

void AppCore::rescanLibrary()
{
    startLibraryScan();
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
