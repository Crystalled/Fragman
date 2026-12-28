#include "library/ClipMedia.h"

#include "editor/ExportQueue.h"
#include "library/Database.h"
#include "library/LibraryModel.h"
#include "library/Thumbnailer.h"

#include <QCursor>
#include <QDrag>
#include <QMimeData>
#include <QMouseEvent>
#include <QPixmap>
#include <QPointer>
#include <QTimer>
#include <QWindow>
#include <memory>
#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <utility>

namespace fragman {

namespace {

constexpr int kWaveformBars = 360;
constexpr int kSampleRate = 4000;
constexpr int kSamplesPerPeak = kSampleRate / 50;
constexpr int kMaxCachedWaveforms = 600;
constexpr int kMaxCachedPosters = 30;
constexpr int kPosterWidth = 1600;
constexpr int kPosterHeight = 900;

void boxBlurLine(const QRgb* in, QRgb* out, int length, int inStep, int outStep, int radius)
{
    int r = 0;
    int g = 0;
    int b = 0;
    const auto at = [&](int i) { return in[std::clamp(i, 0, length - 1) * inStep]; };
    for (int i = -radius; i <= radius; ++i) {
        r += qRed(at(i));
        g += qGreen(at(i));
        b += qBlue(at(i));
    }
    const int span = radius * 2 + 1;
    for (int i = 0; i < length; ++i) {
        out[i * outStep] = qRgb(r / span, g / span, b / span);
        const QRgb leaving = at(i - radius);
        const QRgb entering = at(i + radius + 1);
        r += qRed(entering) - qRed(leaving);
        g += qGreen(entering) - qGreen(leaving);
        b += qBlue(entering) - qBlue(leaving);
    }
}

}

BackdropProvider::BackdropProvider()
    : QQuickImageProvider(QQuickImageProvider::Image, QQmlImageProviderBase::ForceAsynchronousImageLoading)
{
}

QImage BackdropProvider::blurred(const QImage& source)
{
    if (source.isNull()) {
        return {};
    }
    // Filling the small frame would blow up a picture that is a mere stripe.
    const QSize whole = source.size();
    const QSize part(qMin(whole.width(), whole.height() * 4), qMin(whole.height(), whole.width() * 4));
    const QImage visible = part == whole ? source : source.copy(QRect(
        QPoint((whole.width() - part.width()) / 2, (whole.height() - part.height()) / 2), part));
    QImage image = visible.scaled(192, 108, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)
                       .convertToFormat(QImage::Format_RGB32);
    QImage scratch(image.size(), QImage::Format_RGB32);
    const int w = image.width();
    const int h = image.height();
    const int stride = static_cast<int>(image.bytesPerLine() / 4);
    const int scratchStride = static_cast<int>(scratch.bytesPerLine() / 4);
    auto* pixels = reinterpret_cast<QRgb*>(image.bits());
    auto* temp = reinterpret_cast<QRgb*>(scratch.bits());
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < h; ++y) {
            boxBlurLine(pixels + y * stride, temp + y * scratchStride, w, 1, 1, 2);
        }
        for (int x = 0; x < w; ++x) {
            boxBlurLine(temp + x, pixels + x, h, scratchStride, stride, 2);
        }
    }
    return image;
}

QImage BackdropProvider::requestImage(const QString& id, QSize* size, const QSize&)
{
    const QImage image = blurred(QImage(QUrl::fromPercentEncoding(id.toUtf8())));
    if (size) {
        *size = image.size();
    }
    return image;
}

ClipMedia::ClipMedia(Database* db, ExportQueue* exports, LibraryModel* library, QString cacheDir, QObject* parent)
    : QObject(parent)
    , m_db(db)
    , m_exports(exports)
    , m_library(library)
    , m_cacheDir(std::move(cacheDir))
{
    m_pool.setMaxThreadCount(1);
    m_posterPool.setMaxThreadCount(1);
    m_savePool.setMaxThreadCount(1);
    if (!m_exports) {
        return;
    }
    connect(m_exports, &ExportQueue::jobCompleted, this, [this](int jobId, const QString& path) {
        if (jobId != m_copyJobId || jobId == 0) {
            return;
        }
        m_copyJobId = 0;
        m_copiedRanges.insert(m_copyKey, path);
        m_library->copyFileToClipboard(path, QStringLiteral("clip"));
        emit copyStateChanged();
        emit copied(m_copyMediaId);
    });
    connect(m_exports, &ExportQueue::jobFailed, this, [this](int jobId, const QString&) {
        if (jobId != m_copyJobId || jobId == 0) {
            return;
        }
        m_copyJobId = 0;
        emit copyStateChanged();
        emit copyFailed(m_copyMediaId);
    });
    connect(m_exports, &ExportQueue::jobCancelled, this, [this](int jobId) {
        if (jobId == m_copyJobId && jobId != 0) {
            m_copyJobId = 0;
            emit copyStateChanged();
        }
    });
}

ClipMedia::~ClipMedia()
{
    for (const auto& cancel : {m_waveformCancel, m_posterCancel}) {
        if (cancel) {
            *cancel = true;
        }
    }
    m_pool.clear();
    m_posterPool.clear();
    m_pool.waitForDone();
    m_posterPool.waitForDone();
    // A copy the user asked for is finished.
    m_savePool.waitForDone();
}

QList<qreal> ClipMedia::waveform() const { return m_waveform; }
qint64 ClipMedia::posterId() const { return m_posterId; }
QUrl ClipMedia::posterUrl() const { return m_posterUrl; }
bool ClipMedia::isCopying() const { return m_copyJobId != 0; }
bool ClipMedia::ownsJob(int jobId) const { return jobId != 0 && jobId == m_copyJobId; }

QString ClipMedia::backdropUrl(const QString& thumbnailUrl)
{
    const QString path = QUrl(thumbnailUrl).toLocalFile();
    return path.isEmpty()
        ? QString()
        : QStringLiteral("image://backdrop/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
}

QByteArray ClipMedia::readWaveform(const QString& sourcePath, const std::atomic<bool>* cancelled)
{
    const QString ffmpeg = Thumbnailer::resolveFfmpegExecutable();
    if (ffmpeg.isEmpty()) {
        return {};
    }
    QProcess process;
    process.setProgram(ffmpeg);
    process.setProcessEnvironment(Thumbnailer::childEnvironment(ffmpeg));
    process.setStandardErrorFile(QProcess::nullDevice());
    process.setArguments({
        QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-nostdin"),
        QStringLiteral("-threads"), QStringLiteral("1"),
        QStringLiteral("-i"), sourcePath,
        QStringLiteral("-map"), QStringLiteral("0:a:0"), QStringLiteral("-vn"), QStringLiteral("-sn"),
        QStringLiteral("-ac"), QStringLiteral("1"),
        QStringLiteral("-ar"), QString::number(kSampleRate),
        QStringLiteral("-f"), QStringLiteral("s16le"), QStringLiteral("pipe:1")});
    process.start(QIODevice::ReadOnly);
    if (!process.waitForStarted(5000)) {
        return {};
    }

    QList<int> peaks;
    QByteArray pending;
    int current = 0;
    int inPeak = 0;
    constexpr qint64 kLongestMs = 10 * 60 * 1000;
    QElapsedTimer total;
    total.start();
    QElapsedTimer idle;
    idle.start();
    while (true) {
        const bool more = process.waitForReadyRead(200);
        const QByteArray chunk = process.readAllStandardOutput();
        if ((cancelled && *cancelled) || idle.elapsed() > 20000 || total.elapsed() > kLongestMs) {
            process.kill();
            process.waitForFinished(1000);
            return {};
        }
        if (chunk.isEmpty()) {
            if (!more && process.state() == QProcess::NotRunning) {
                break;
            }
            continue;
        }
        idle.restart();
        pending += chunk;
        const qsizetype count = pending.size() / 2;
        const auto* samples = reinterpret_cast<const qint16*>(pending.constData());
        for (qsizetype i = 0; i < count; ++i) {
            current = std::max(current, std::abs(static_cast<int>(samples[i])));
            if (++inPeak == kSamplesPerPeak) {
                peaks.append(current);
                current = 0;
                inPeak = 0;
            }
        }
        pending.remove(0, count * 2);
    }
    if (peaks.isEmpty()) {
        return {};
    }

    QByteArray levels(kWaveformBars, '\0');
    const int loudest = std::max(1, *std::max_element(peaks.cbegin(), peaks.cend()));
    for (int bar = 0; bar < kWaveformBars; ++bar) {
        const qsizetype from = bar * peaks.size() / kWaveformBars;
        const qsizetype to = std::max(from + 1, (bar + 1) * peaks.size() / kWaveformBars);
        const int peak = *std::max_element(peaks.cbegin() + from, peaks.cbegin() + std::min(to, peaks.size()));
        levels[bar] = static_cast<char>(std::lround(255.0 * std::pow(static_cast<double>(peak) / loudest, 0.8)));
    }
    return levels;
}

void ClipMedia::applyWaveform(qint64 mediaId, const QByteArray& levels)
{
    if (mediaId != m_waveformId) {
        return;
    }
    m_waveform.clear();
    m_waveform.reserve(levels.size());
    for (const char level : levels) {
        m_waveform.append(static_cast<uchar>(level) / 255.0);
    }
    emit waveformChanged();
}

void ClipMedia::loadWaveform(qint64 mediaId)
{
    if (mediaId == m_waveformId) {
        return;
    }
    m_waveformId = mediaId;
    if (!m_waveform.isEmpty()) {
        m_waveform.clear();
        emit waveformChanged();
    }
    m_pool.clear();
    if (m_waveformCancel) {
        *m_waveformCancel = true;
    }
    const std::optional<MediaItem> item = m_db ? m_db->getById(mediaId) : std::nullopt;
    if (!item || item->mediaType == QStringLiteral("screenshot")) {
        return;
    }

    const QString cachePath = QDir(m_cacheDir).filePath(
        QStringLiteral("%1-%2.wave").arg(mediaId).arg(QFileInfo(item->filePath).size()));
    QFile cached(cachePath);
    if (cached.open(QIODevice::ReadOnly) && cached.size() == kWaveformBars) {
        applyWaveform(mediaId, cached.readAll());
        return;
    }

    m_waveformCancel = std::make_shared<std::atomic<bool>>(false);
    m_pool.start([this, mediaId, cachePath, source = item->filePath, cancel = m_waveformCancel]() {
        const QByteArray levels = readWaveform(source, cancel.get());
        if (*cancel || levels.isEmpty()) {
            return;
        }
        QDir().mkpath(m_cacheDir);
        QSaveFile file(cachePath);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(levels);
            file.commit();
        }
        trimCache();
        QMetaObject::invokeMethod(this, [this, mediaId, levels]() { applyWaveform(mediaId, levels); }, Qt::QueuedConnection);
    });
}

void ClipMedia::loadPoster(qint64 mediaId)
{
    if (mediaId == m_posterId) {
        return;
    }
    m_posterId = mediaId;
    m_posterUrl.clear();
    m_posterPool.clear();
    if (m_posterCancel) {
        *m_posterCancel = true;
    }
    const std::optional<MediaItem> item = m_db && mediaId > 0 ? m_db->getById(mediaId) : std::nullopt;
    if (item && item->mediaType != QStringLiteral("screenshot")) {
        const QString path = QDir(m_cacheDir).filePath(
            QStringLiteral("%1-%2.webp").arg(mediaId).arg(QFileInfo(item->filePath).size()));
        if (QFileInfo(path).size() > 0) {
            m_posterUrl = QUrl::fromLocalFile(path);
        } else {
            m_posterCancel = std::make_shared<std::atomic<bool>>(false);
            m_posterPool.start([this, mediaId, path, source = item->filePath, cancel = m_posterCancel]() {
                if (*cancel ||
                    !Thumbnailer::generateVideoThumbnail(source, path, QString(), kPosterWidth, kPosterHeight, cancel.get())) {
                    return;
                }
                trimCache();
                QMetaObject::invokeMethod(this, [this, mediaId, path]() {
                    if (mediaId == m_posterId) {
                        m_posterUrl = QUrl::fromLocalFile(path);
                        emit posterChanged();
                    }
                }, Qt::QueuedConnection);
            });
        }
    }
    emit posterChanged();
}

void ClipMedia::trimCache() const
{
    const auto keepNewest = [this](const QString& pattern, int count) {
        const QFileInfoList files = QDir(m_cacheDir).entryInfoList({pattern}, QDir::Files, QDir::Time);
        for (qsizetype i = count; i < files.size(); ++i) {
            QFile::remove(files.at(i).absoluteFilePath());
        }
    };
    keepNewest(QStringLiteral("*.wave"), kMaxCachedWaveforms);
    keepNewest(QStringLiteral("*.webp"), kMaxCachedPosters);
}

void ClipMedia::copyMedia(qint64 mediaId)
{
    const std::optional<MediaItem> item = m_db ? m_db->getById(mediaId) : std::nullopt;
    if (!item || !QFileInfo::exists(item->filePath)) {
        emit copyFailed(mediaId);
        return;
    }
    m_library->copyFileToClipboard(item->filePath, item->mediaType);
    emit copied(mediaId);
}

void ClipMedia::saveCopy(qint64 mediaId, const QString& folder)
{
    const std::optional<MediaItem> item = m_db ? m_db->getById(mediaId) : std::nullopt;
    const QDir target(folder.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DesktopLocation) : folder);
    if (!item || !QFileInfo::exists(item->filePath) || !target.exists()) {
        emit copySaveFailed(mediaId);
        return;
    }
    // Recordings can be many gigabytes.
    m_savePool.start([this, mediaId, target, source = item->filePath]() {
        const QFileInfo info(source);
        QString path = target.filePath(info.fileName());
        for (int n = 2; QFileInfo::exists(path); ++n) {
            path = target.filePath(QStringLiteral("%1 (%2).%3").arg(info.completeBaseName()).arg(n).arg(info.suffix()));
        }
        const bool saved = QFile::copy(source, path);
        QMetaObject::invokeMethod(this, [this, mediaId, saved]() {
            if (saved) {
                emit copySaved(mediaId);
            } else {
                emit copySaveFailed(mediaId);
            }
        }, Qt::QueuedConnection);
    });
}

void ClipMedia::copyRange(qint64 mediaId, qint64 startMs, qint64 endMs, int targetSizeMb)
{
    if (!m_exports || m_copyJobId != 0) {
        return;
    }
    const QString key = QStringLiteral("%1:%2:%3:%4").arg(mediaId).arg(startMs).arg(endMs).arg(targetSizeMb);
    const QString previous = m_copiedRanges.value(key);
    if (!previous.isEmpty() && QFileInfo::exists(previous)) {
        m_library->copyFileToClipboard(previous, QStringLiteral("clip"));
        emit copied(mediaId);
        return;
    }
    m_copyKey = key;
    m_copyMediaId = mediaId;
    m_copyJobId = targetSizeMb > 0
        ? m_exports->enqueueTargetSizeExport(mediaId, startMs, endMs, targetSizeMb, true)
        : m_exports->enqueueLosslessTrim(mediaId, startMs, endMs);
    if (m_copyJobId == 0) {
        emit copyFailed(mediaId);
        return;
    }
    emit copyStateChanged();
}

void ClipMedia::dragOut(const QVariantList& mediaIds)
{
    auto mime = std::make_unique<QMimeData>();
    QList<QUrl> urls;
    QImage picture;
    for (const QVariant& id : mediaIds) {
        const auto item = m_db ? m_db->getById(id.toLongLong()) : std::nullopt;
        if (item && QFileInfo::exists(item->filePath)) {
            urls.append(QUrl::fromLocalFile(item->filePath));
            if (picture.isNull()) {
                picture = QImage(item->thumbnailPath);
            }
        }
    }
    QWindow* window = QGuiApplication::focusWindow();
    if (urls.isEmpty() || !window) {
        return;
    }
    mime->setUrls(urls);
    // The drag runs its own event loop, so the handler that asked for it has to return first.
    QTimer::singleShot(0, window, [window, picture, data = mime.release()]() {
        auto* drag = new QDrag(window);
        drag->setMimeData(data);
        if (!picture.isNull()) {
            constexpr int kWidth = 160;
            QPixmap preview = QPixmap::fromImage(picture.scaledToWidth(
                qRound(kWidth * window->devicePixelRatio()), Qt::SmoothTransformation));
            preview.setDevicePixelRatio(window->devicePixelRatio());
            drag->setPixmap(preview);
            drag->setHotSpot(QPoint(kWidth / 2, 20));
        }
        const QPointer<QWindow> guard(window);
        drag->exec(Qt::CopyAction, Qt::CopyAction);
        if (guard) {
            // The release went to the program that took the files.
            const QPointF global = QCursor::pos();
            QMouseEvent release(QEvent::MouseButtonRelease, guard->mapFromGlobal(global), global,
                                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(guard, &release);
        }
    });
}

void ClipMedia::copyText(const QString& text) const
{
    if (QClipboard* clipboard = QGuiApplication::clipboard()) {
        clipboard->setText(text);
    }
}

}
