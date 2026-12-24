#include "library/ClipMedia.h"

#include "editor/ExportQueue.h"
#include "library/Database.h"
#include "library/LibraryModel.h"
#include "library/Thumbnailer.h"

#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QProcess>
#include <QSaveFile>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <utility>

namespace clipstudio {

namespace {

constexpr int kWaveformBars = 360;
constexpr int kSampleRate = 4000;
constexpr int kSamplesPerPeak = kSampleRate / 50;
constexpr int kMaxCachedWaveforms = 600;
constexpr int kFilmstripFrames = 14;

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
    QImage image = source.scaled(192, 108, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)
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
}

ClipMedia::~ClipMedia()
{
    m_stopping = true;
    m_pool.clear();
    m_pool.waitForDone();
}

QList<qreal> ClipMedia::waveform() const { return m_waveform; }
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
    QElapsedTimer idle;
    idle.start();
    while (true) {
        const bool more = process.waitForReadyRead(200);
        const QByteArray chunk = process.readAllStandardOutput();
        if ((cancelled && *cancelled) || idle.elapsed() > 20000) {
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

    m_pool.start([this, mediaId, cachePath, source = item->filePath]() {
        const QByteArray levels = readWaveform(source, &m_stopping);
        if (m_stopping || levels.isEmpty()) {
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

void ClipMedia::trimCache() const
{
    for (const QString& pattern : {QStringLiteral("*.wave"), QStringLiteral("*.jpg")}) {
        const QFileInfoList files = QDir(m_cacheDir).entryInfoList({pattern}, QDir::Files, QDir::Time);
        for (qsizetype i = kMaxCachedWaveforms; i < files.size(); ++i) {
            QFile::remove(files.at(i).absoluteFilePath());
        }
    }
}

QUrl ClipMedia::filmstrip() const
{
    return m_filmstrip;
}

bool ClipMedia::renderFilmstrip(
    const QString& sourcePath, qint64 durationMs, const QString& outputPath, const std::atomic<bool>* cancelled)
{
    const QString ffmpeg = Thumbnailer::resolveFfmpegExecutable();
    if (ffmpeg.isEmpty() || durationMs <= 0) {
        return false;
    }
    // One seek per frame keeps the cost the same for a short clip and an hour-long recording.
    QStringList args{QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-nostdin")};
    QString graph;
    QString pads;
    for (int i = 0; i < kFilmstripFrames; ++i) {
        const double second = durationMs * (i + 0.5) / kFilmstripFrames / 1000.0;
        args << QStringLiteral("-threads") << QStringLiteral("1") << QStringLiteral("-noaccurate_seek")
             << QStringLiteral("-an") << QStringLiteral("-ss") << QString::number(second, 'f', 3)
             << QStringLiteral("-i") << sourcePath;
        graph += QStringLiteral("[%1:v:0]trim=end_frame=1,setpts=0,scale=160:90:force_original_aspect_ratio=increase:"
                                "flags=fast_bilinear,crop=160:90,format=yuvj420p,setsar=1[f%1];").arg(i);
        pads += QStringLiteral("[f%1]").arg(i);
    }
    graph += pads + QStringLiteral("hstack=inputs=%1[out]").arg(kFilmstripFrames);
    args << QStringLiteral("-filter_complex") << graph << QStringLiteral("-map") << QStringLiteral("[out]")
         << QStringLiteral("-frames:v") << QStringLiteral("1") << QStringLiteral("-q:v") << QStringLiteral("4")
         << QStringLiteral("-update") << QStringLiteral("1") << outputPath;

    QProcess process;
    process.setProcessEnvironment(Thumbnailer::childEnvironment(ffmpeg));
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(ffmpeg, args, QIODevice::NotOpen);
    QElapsedTimer elapsed;
    elapsed.start();
    while (!process.waitForFinished(200)) {
        if (process.state() == QProcess::NotRunning) {
            break;
        }
        if ((cancelled && *cancelled) || elapsed.elapsed() > 30000) {
            process.kill();
            process.waitForFinished(1000);
            QFile::remove(outputPath);
            return false;
        }
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 && QFileInfo(outputPath).size() > 0;
}

void ClipMedia::loadFilmstrip(qint64 mediaId)
{
    if (mediaId == m_filmstripId) {
        return;
    }
    m_filmstripId = mediaId;
    if (!m_filmstrip.isEmpty()) {
        m_filmstrip.clear();
        emit filmstripChanged();
    }
    const std::optional<MediaItem> item = m_db ? m_db->getById(mediaId) : std::nullopt;
    if (!item || item->mediaType == QStringLiteral("screenshot")) {
        return;
    }
    const QString cachePath = QDir(m_cacheDir).filePath(
        QStringLiteral("%1-%2.jpg").arg(mediaId).arg(QFileInfo(item->filePath).size()));
    const auto apply = [this, mediaId, cachePath]() {
        if (mediaId == m_filmstripId) {
            m_filmstrip = QUrl::fromLocalFile(cachePath);
            emit filmstripChanged();
        }
    };
    if (QFileInfo(cachePath).size() > 0) {
        apply();
        return;
    }
    m_pool.start([this, cachePath, apply, source = item->filePath, durationMs = item->durationMs]() {
        QDir().mkpath(m_cacheDir);
        const QString partial = cachePath + QStringLiteral(".part.jpg");
        if (!renderFilmstrip(source, durationMs, partial, &m_stopping) || m_stopping) {
            return;
        }
        QFile::remove(cachePath);
        if (QFile::rename(partial, cachePath)) {
            trimCache();
            QMetaObject::invokeMethod(this, apply, Qt::QueuedConnection);
        }
    });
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

void ClipMedia::copyText(const QString& text) const
{
    if (QClipboard* clipboard = QGuiApplication::clipboard()) {
        clipboard->setText(text);
    }
}

}
