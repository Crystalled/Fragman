#include "library/Thumbnailer.h"

#include "library/HdrColors.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMutexLocker>
#include <QProcess>
#include <QRegularExpression>
#include <QRunnable>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/resource.h>
#endif

namespace fragman {

namespace {
constexpr int kTargetWidth = 640;
constexpr int kTargetHeight = 360;
constexpr int kWebpQuality = 82;
constexpr int kFfmpegTimeoutMs = 8000;

bool isImageFile(const QString& path)
{
    static const QStringList kImageSuffixes{
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
        QStringLiteral("webp"), QStringLiteral("gif")};
    return kImageSuffixes.contains(QFileInfo(path).suffix().toLower());
}

bool replaceFile(const QString& from, const QString& to)
{
    QFile::remove(to);
    return QFile::rename(from, to);
}
}

Thumbnailer::Thumbnailer(QString cacheDir, QObject* parent)
    : QObject(parent)
    , m_cacheDir(cacheDir.isEmpty() ? resolveDefaultCacheDir() : std::move(cacheDir))
{
    m_pool.setMaxThreadCount(2);
    QDir().mkpath(m_cacheDir);

    // Thumbnails from before the larger size and the uncropped images are dropped once and made again on demand.
    QFile marker(QDir(m_cacheDir).filePath(QStringLiteral(".size-640-whole")));
    if (!marker.exists() && marker.open(QIODevice::WriteOnly)) {
        QDir cache(m_cacheDir);
        for (const QString& name : cache.entryList({QStringLiteral("*.webp")}, QDir::Files)) {
            cache.remove(name);
        }
    }
}

Thumbnailer::~Thumbnailer()
{
    m_stopping = true;
    m_pool.clear();
    m_pool.waitForDone();
}

QString Thumbnailer::resolveDefaultCacheDir()
{
    QString baseDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (baseDir.isEmpty()) {
        baseDir = QDir::homePath() + QStringLiteral("/.cache/Fragman");
    }
    return QDir(baseDir).filePath(QStringLiteral("thumbnails"));
}

void Thumbnailer::setCacheDirectory(const QString& cacheDir)
{
    QMutexLocker locker(&m_mutex);
    m_cacheDir = cacheDir.isEmpty() ? resolveDefaultCacheDir() : cacheDir;
    QDir().mkpath(m_cacheDir);
}

QString Thumbnailer::cacheDirectory() const
{
    QMutexLocker locker(&m_mutex);
    return m_cacheDir;
}

QString Thumbnailer::thumbnailPathFor(qint64 mediaId) const
{
    QMutexLocker locker(&m_mutex);
    return QDir(m_cacheDir).filePath(QStringLiteral("%1.webp").arg(mediaId));
}

void Thumbnailer::waitForDone()
{
    m_pool.waitForDone();
}

bool Thumbnailer::markFinished(qint64 mediaId, bool ok)
{
    QMutexLocker locker(&m_mutex);
    m_inFlight.remove(mediaId);
    if (m_discarded.remove(mediaId)) {
        QFile::remove(QDir(m_cacheDir).filePath(QStringLiteral("%1.webp").arg(mediaId)));
        return false;
    }
    if (ok) {
        m_ready.insert(mediaId);
    }
    return ok;
}

void Thumbnailer::discard(qint64 mediaId)
{
    QMutexLocker locker(&m_mutex);
    m_ready.remove(mediaId);
    m_failed.remove(mediaId);
    m_probed.remove(mediaId);
    if (m_inFlight.contains(mediaId)) {
        m_discarded.insert(mediaId);
    }
    QFile::remove(QDir(m_cacheDir).filePath(QStringLiteral("%1.webp").arg(mediaId)));
}

void Thumbnailer::removeOrphans(const QSet<qint64>& knownIds)
{
    const QString cacheDir = cacheDirectory();
    const QDateTime cutoff = QDateTime::currentDateTime();
    m_pool.start([this, cacheDir, cutoff, knownIds]() {
        const QFileInfoList files = QDir(cacheDir).entryInfoList({QStringLiteral("*.webp")}, QDir::Files);
        for (const QFileInfo& file : files) {
            if (m_stopping) {
                return;
            }
            bool numeric = false;
            const qint64 id = file.baseName().toLongLong(&numeric);
            const bool partial = file.fileName() == QStringLiteral("%1.part.webp").arg(id);
            const bool complete = file.fileName() == QStringLiteral("%1.webp").arg(id);
            if (numeric && (partial || (complete && !knownIds.contains(id))) && file.lastModified() < cutoff) {
                QFile::remove(file.absoluteFilePath());
            }
        }
    });
}

void Thumbnailer::beginBatch()
{
    ++m_batch;
}

void Thumbnailer::announceVideoInfo(qint64 mediaId, const VideoInfo& info)
{
    if (info.durationMs > 0 || info.width > 0) {
        QMetaObject::invokeMethod(this, [this, mediaId, info]() {
            emit videoInfoReady(mediaId, info.durationMs, info.width, info.height);
        }, Qt::QueuedConnection);
    }
}

void Thumbnailer::requestVideoInfo(qint64 mediaId, const QString& sourcePath)
{
    if (mediaId <= 0 || isImageFile(sourcePath) || !QFileInfo::exists(sourcePath)) {
        return;
    }
    {
        QMutexLocker locker(&m_mutex);
        const qint64 size = QFileInfo(sourcePath).size();
        if (m_probed.value(mediaId, -1) == size) {
            return;
        }
        m_probed.insert(mediaId, size);
    }
    m_pool.start([this, mediaId, sourcePath]() {
        if (m_stopping) {
            return;
        }
        announceVideoInfo(mediaId, probeVideo(sourcePath));
    }, m_batch);
}

void Thumbnailer::requestThumbnail(qint64 mediaId, const QString& sourcePath, const QString& mediaType)
{
    Q_UNUSED(mediaType);
    if (mediaId <= 0 || sourcePath.isEmpty()) {
        return;
    }

    const auto announce = [this](qint64 id, const QString& path) {
        QMetaObject::invokeMethod(
            this, [this, id, path]() { emit thumbnailReady(id, path); }, Qt::QueuedConnection);
    };

    QString destPath;
    std::pair<qint64, qint64> sourceStamp;
    {
        QMutexLocker locker(&m_mutex);
        if (m_inFlight.contains(mediaId)) {
            return;
        }
        destPath = QDir(m_cacheDir).filePath(QStringLiteral("%1.webp").arg(mediaId));
        if (m_ready.contains(mediaId) && QFileInfo(destPath).size() > 0) {
            locker.unlock();
            announce(mediaId, destPath);
            return;
        }
        const QFileInfo srcInfo(sourcePath);
        if (!srcInfo.exists() || srcInfo.size() <= 0) {
            return;
        }
        sourceStamp = {srcInfo.size(), srcInfo.lastModified().toMSecsSinceEpoch()};
        const auto failed = m_failed.constFind(mediaId);
        if (failed != m_failed.constEnd() && *failed == sourceStamp) {
            return;
        }
        m_inFlight.insert(mediaId);
        if (!isImageFile(sourcePath)) {
            m_probed.insert(mediaId, srcInfo.size());
        }
        QDir().mkpath(m_cacheDir);
    }

    m_pool.start([this, announce, mediaId, sourcePath, destPath, sourceStamp]() {
        const QString partPath = destPath.chopped(5) + QStringLiteral(".part.webp");
        bool ok = isImageFile(sourcePath) &&
            generateImageThumbnail(sourcePath, partPath, kTargetWidth, kTargetHeight);
        if (!ok && !m_stopping) {
            bool hdr = false;
            if (!isImageFile(sourcePath)) {
                const VideoInfo info = probeVideo(sourcePath);
                hdr = info.hdr;
                announceVideoInfo(mediaId, info);
            }
            ok = runVideoThumbnail(sourcePath, partPath, {}, kTargetWidth, kTargetHeight, hdr, &m_stopping);
        }
        ok = ok && replaceFile(partPath, destPath);
        if (!ok) {
            QFile::remove(partPath);
            if (!m_stopping) {
                QMutexLocker locker(&m_mutex);
                m_failed.insert(mediaId, sourceStamp);
            }
        }
        if (markFinished(mediaId, ok)) {
            announce(mediaId, destPath);
        }
    }, m_batch);
}

bool Thumbnailer::generateImageThumbnail(
    const QString& srcPath,
    const QString& destPath,
    int targetW,
    int targetH)
{
    QImageReader reader(srcPath);
    reader.setAutoTransform(true);
    const QSize fullSize = reader.size();
    if (fullSize.isValid()) {
        QSize wanted(targetW * 2, targetH * 2);
        if (reader.transformation() & QImageIOHandler::TransformationRotate90) {
            wanted.transpose();
        }
        const QSize reduced = fullSize.scaled(wanted, Qt::KeepAspectRatio);
        if (reduced.width() < fullSize.width()) {
            reader.setScaledSize(reduced);
        }
    }
    const QImage src = reader.read();
    if (src.isNull()) {
        return false;
    }

    const bool larger = src.width() > targetW || src.height() > targetH;
    const QImage scaled = larger ? src.scaled(targetW, targetH, Qt::KeepAspectRatio, Qt::SmoothTransformation) : src;

    QDir().mkpath(QFileInfo(destPath).absolutePath());
    if (scaled.save(destPath, "WEBP", kWebpQuality)) {
        return true;
    }

    const QString ffmpeg = resolveFfmpegExecutable();
    if (!ffmpeg.isEmpty()) {
        const QString tempPng = destPath + QStringLiteral(".tmp.png");
        if (scaled.save(tempPng, "PNG")) {
            const bool encoded = generateVideoThumbnail(tempPng, destPath, ffmpeg, scaled.width(), scaled.height());
            QFile::remove(tempPng);
            if (encoded) {
                return true;
            }
        }
    }

    return scaled.save(destPath, "PNG");
}

QString Thumbnailer::resolveFfmpegExecutable()
{
    const QString appDir = QCoreApplication::applicationDirPath();
#ifdef _WIN32
    const QStringList candidates{
        QDir(appDir).filePath(QStringLiteral("ffmpeg.exe")),
        QDir(appDir).filePath(QStringLiteral("ffmpeg/bin/ffmpeg.exe")),
    };
#else
    const QStringList candidates{
        QDir(appDir).filePath(QStringLiteral("ffmpeg")),
        QDir(appDir).filePath(QStringLiteral("ffmpeg/bin/ffmpeg")),
    };
#endif
    for (const QString& path : candidates) {
        const QFileInfo info(path);
        if (info.isFile() && info.isExecutable()) {
            return path;
        }
    }
    return QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
}

QProcessEnvironment Thumbnailer::childEnvironment(const QString& program)
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
#ifndef _WIN32
    const QString appDir = QDir::cleanPath(env.value(QStringLiteral("APPDIR")));
    const auto inAppDir = [&appDir](const QString& path) {
        const QString clean = QDir::cleanPath(path);
        return clean == appDir || clean.startsWith(appDir + QLatin1Char('/'));
    };
    if (appDir.isEmpty() || appDir == QStringLiteral("/") || inAppDir(program)) {
        return env;
    }
    static const char* const kPathVars[] = {
        "LD_LIBRARY_PATH", "LD_PRELOAD", "QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH",
        "QML_IMPORT_PATH", "QML2_IMPORT_PATH", "PATH", "XDG_DATA_DIRS"};
    for (const char* name : kPathVars) {
        const QString key = QString::fromLatin1(name);
        if (!env.contains(key)) {
            continue;
        }
        QStringList kept;
        const QStringList entries = env.value(key).split(QLatin1Char(':'), Qt::SkipEmptyParts);
        for (const QString& entry : entries) {
            if (!inAppDir(entry)) {
                kept.append(entry);
            }
        }
        if (kept.isEmpty()) {
            env.remove(key);
        } else {
            env.insert(key, kept.join(QLatin1Char(':')));
        }
    }
#else
    Q_UNUSED(program);
#endif
    return env;
}

Thumbnailer::VideoInfo Thumbnailer::probeVideo(const QString& path)
{
    VideoInfo result;
    const QString ffmpeg = resolveFfmpegExecutable();
    if (ffmpeg.isEmpty() || QFileInfo(path).size() <= 0) {
        return result;
    }
    QProcess proc;
#ifdef _WIN32
    proc.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    proc.setProcessEnvironment(childEnvironment(ffmpeg));
    proc.start(ffmpeg, {QStringLiteral("-hide_banner"), QStringLiteral("-nostdin"), QStringLiteral("-i"), path});
    if (!proc.waitForFinished(2000)) {
        proc.kill();
        proc.waitForFinished(500);
        return result;
    }
    const QString text = QString::fromUtf8(proc.readAllStandardError());

    static const QRegularExpression durationRe(QStringLiteral("Duration: (\\d+):(\\d+):(\\d+)\\.(\\d+)"));
    static const QRegularExpression sizeRe(QStringLiteral("Stream #[^\\n]*Video:[^\\n]*?[ ,](\\d{2,5})x(\\d{2,5})"));
    static const QRegularExpression rotationRe(QStringLiteral("rotation of -?(?:90|270)\\."));
    if (const auto m = durationRe.match(text); m.hasMatch()) {
        result.durationMs = ((m.captured(1).toLongLong() * 60 + m.captured(2).toLongLong()) * 60 +
                             m.captured(3).toLongLong()) * 1000 +
            m.captured(4).leftJustified(3, QLatin1Char('0')).left(3).toLongLong();
    }
    if (const auto m = sizeRe.match(text); m.hasMatch()) {
        result.width = m.captured(1).toInt();
        result.height = m.captured(2).toInt();
        if (rotationRe.match(text).hasMatch()) {
            std::swap(result.width, result.height);
        }
    }
    static const QRegularExpression hdrRe(QStringLiteral("Stream #[^\\n]*Video:[^\\n]*smpte2084"));
    result.hdr = hdrRe.match(text).hasMatch();
    return result;
}

bool Thumbnailer::generateVideoThumbnail(
    const QString& srcPath,
    const QString& destPath,
    const QString& ffmpegPath,
    int targetW,
    int targetH,
    const std::atomic_bool* cancel)
{
    const bool hdr = !isImageFile(srcPath) && probeVideo(srcPath).hdr;
    return runVideoThumbnail(srcPath, destPath, ffmpegPath, targetW, targetH, hdr, cancel);
}

bool Thumbnailer::runVideoThumbnail(
    const QString& srcPath,
    const QString& destPath,
    const QString& ffmpegPath,
    int targetW,
    int targetH,
    bool hdr,
    const std::atomic_bool* cancel)
{
    const QString ffmpeg = ffmpegPath.isEmpty() ? resolveFfmpegExecutable() : ffmpegPath;
    const QFileInfo srcInfo(srcPath);
    if (ffmpeg.isEmpty() || !srcInfo.exists() || srcInfo.size() <= 0) {
        return false;
    }

    QDir().mkpath(QFileInfo(destPath).absolutePath());

    const QString colors = hdr ? hdr::toSdrVideoFilter() : QString();
    auto runAtOffset = [&](const QString& seekStr) -> bool {
        QProcess proc;
#ifdef _WIN32
        proc.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
            args->flags |= CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS;
        });
#else
        proc.setChildProcessModifier([]() { setpriority(PRIO_PROCESS, 0, 10); });
#endif
        proc.setProcessEnvironment(childEnvironment(ffmpeg));
        QString filter = QStringLiteral("scale=%1:%2:force_original_aspect_ratio=increase,crop=%1:%2")
                             .arg(targetW)
                             .arg(targetH);
        if (!colors.isEmpty()) {
            filter += QLatin1Char(',') + colors;
        }
        const QStringList args{
            QStringLiteral("-y"),
            QStringLiteral("-hide_banner"),
            QStringLiteral("-loglevel"),
            QStringLiteral("error"),
            QStringLiteral("-nostdin"),
            QStringLiteral("-threads"),
            QStringLiteral("1"),
            QStringLiteral("-ss"),
            seekStr,
            QStringLiteral("-i"),
            srcPath,
            QStringLiteral("-an"),
            QStringLiteral("-sn"),
            QStringLiteral("-dn"),
            QStringLiteral("-frames:v"),
            QStringLiteral("1"),
            QStringLiteral("-vf"),
            filter,
            QStringLiteral("-c:v"),
            QStringLiteral("libwebp"),
            QStringLiteral("-quality"),
            QString::number(kWebpQuality),
            destPath,
        };
        proc.start(ffmpeg, args);
        QElapsedTimer timer;
        timer.start();
        const auto cancelled = [cancel]() { return cancel && cancel->load(); };
        while (proc.state() != QProcess::NotRunning && !proc.waitForFinished(100) &&
               timer.elapsed() < kFfmpegTimeoutMs && !cancelled()) {
        }
        if (proc.state() != QProcess::NotRunning) {
            proc.kill();
            proc.waitForFinished(1000);
            QFile::remove(destPath);
            return false;
        }
        const bool ok = proc.exitStatus() == QProcess::NormalExit &&
                        proc.exitCode() == 0 &&
                        QFileInfo::exists(destPath) &&
                        QFileInfo(destPath).size() > 0;
        if (!ok) {
            QFile::remove(destPath);
        }
        return ok;
    };

    if (!isImageFile(srcPath) && runAtOffset(QStringLiteral("00:00:01"))) {
        return true;
    }
    return !(cancel && cancel->load()) && runAtOffset(QStringLiteral("00:00:00"));
}

}
