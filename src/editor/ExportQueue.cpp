#include "editor/ExportQueue.h"
#include "core/ConfigManager.h"
#include "library/Database.h"
#include "library/FileTrash.h"
#include "library/LibraryModel.h"
#include "library/HdrColors.h"
#include "library/Thumbnailer.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#elif defined(Q_OS_UNIX)
#include <sys/resource.h>
#endif

namespace fragman {

namespace {

QString nullSinkPath()
{
#ifdef Q_OS_WIN
    return QStringLiteral("NUL");
#else
    return QStringLiteral("/dev/null");
#endif
}

QString formatSecondsArg(qint64 ms)
{
    const double sec = std::max(0.0, static_cast<double>(ms) / 1000.0);
    return QString::number(sec, 'f', 3);
}

int makeEvenDimension(int v)
{
    if (v <= 2) {
        return 2;
    }
    return (v / 2) * 2;
}

int makeEvenOffset(int v)
{
    return (std::max(0, v) / 2) * 2;
}

QString vaapiDevicePath()
{
    const QDir dri(QStringLiteral("/dev/dri"));
    const QStringList nodes = dri.entryList({QStringLiteral("renderD*")}, QDir::System, QDir::Name);
    return dri.filePath(nodes.isEmpty() ? QStringLiteral("renderD128") : nodes.first());
}

bool hasEffectiveCrop(const ExportQueue::Job& job)
{
    return job.cropRect.isValid() && job.cropRect.width() > 2 && job.cropRect.height() > 2 &&
        (job.cropRect.width() < job.srcWidth || job.cropRect.height() < job.srcHeight);
}

bool isVaapiEncoder(const QString& encoderName)
{
    return encoderName.endsWith(QStringLiteral("_vaapi"));
}

QString appendVaapiHwuploadFilter(const QString& vf)
{
    const QString hwSuffix = QStringLiteral("format=nv12,hwupload");
    if (vf.isEmpty()) {
        return hwSuffix;
    }
    if (vf.endsWith(hwSuffix)) {
        return vf;
    }
    return vf + QLatin1Char(',') + hwSuffix;
}

void appendHardwareEncoderArgs(QStringList& args, const QString& encoderName)
{
    args << QStringLiteral("-c:v") << encoderName;
    if (isVaapiEncoder(encoderName)) {
        args << QStringLiteral("-rc_mode") << QStringLiteral("VBR");
        return;
    }
    if (encoderName == QStringLiteral("h264_amf")) {
        args << QStringLiteral("-rc") << QStringLiteral("vbr_peak")
             << QStringLiteral("-quality") << QStringLiteral("speed");
    } else if (encoderName == QStringLiteral("h264_nvenc")) {
        args << QStringLiteral("-rc") << QStringLiteral("vbr")
             << QStringLiteral("-preset") << QStringLiteral("p4");
    }
    const QString pixFmt = (encoderName == QStringLiteral("h264_qsv"))
        ? QStringLiteral("nv12")
        : QStringLiteral("yuv420p");
    args << QStringLiteral("-pix_fmt") << pixFmt;
}

QString buildAudioFilterChain(double speed, double volPct)
{
    QStringList filters;
    const double clampedSpeed = std::clamp(speed, 0.25, 2.0);
    if (std::abs(clampedSpeed - 1.0) >= 0.01) {
        if (clampedSpeed < 0.5) {
            filters.append(QStringLiteral("atempo=0.5"));
            filters.append(QStringLiteral("atempo=%1").arg(QString::number(clampedSpeed / 0.5, 'f', 4)));
        } else {
            filters.append(QStringLiteral("atempo=%1").arg(QString::number(clampedSpeed, 'f', 4)));
        }
    }
    const double clampedVol = std::clamp(volPct, 0.0, 100.0);
    if (std::abs(clampedVol - 100.0) >= 0.5) {
        filters.append(QStringLiteral("volume=%1").arg(QString::number(clampedVol / 100.0, 'f', 4)));
    }
    return filters.join(QLatin1Char(','));
}

// Track ids follow the player: 1-based among the audio streams of the file.
// An untouched mixer yields an empty list so the recorded master mix is kept.
constexpr int kLowestVideoKbps = 250;
constexpr int kLowestAudioKbps = 96;
// The rest goes to the container.
constexpr double kMuxShare = 0.94;
// Encoding again needs some more than the source to look the same.
constexpr double kReencodeRoom = 1.5;

QList<ExportQueue::AudioTrackMix> parseAudioMix(const QVariantList& tracks)
{
    QList<ExportQueue::AudioTrackMix> mix;
    bool changed = false;
    for (const QVariant& value : tracks) {
        const QVariantMap track = value.toMap();
        ExportQueue::AudioTrackMix entry;
        entry.stream = track.value(QStringLiteral("id")).toInt() - 1;
        entry.enabled = track.value(QStringLiteral("enabled"), true).toBool();
        entry.gainDb = std::clamp(track.value(QStringLiteral("gainDb")).toDouble(), -24.0, 12.0);
        if (entry.stream < 0) {
            return {};
        }
        changed = changed || !entry.enabled || std::abs(entry.gainDb) >= 0.05;
        mix.append(entry);
    }
    return changed ? mix : QList<ExportQueue::AudioTrackMix>{};
}

bool isSilentMix(const QList<ExportQueue::AudioTrackMix>& mix)
{
    return !mix.isEmpty() && std::none_of(mix.cbegin(), mix.cend(), [](const auto& track) { return track.enabled; });
}

void appendAudioSource(QStringList& args, const QList<ExportQueue::AudioTrackMix>& mix, const QString& audioFilter)
{
    if (mix.isEmpty()) {
        args << QStringLiteral("-map") << QStringLiteral("0:a:0?");
        if (!audioFilter.isEmpty()) {
            args << QStringLiteral("-af") << audioFilter;
        }
        return;
    }
    QStringList graph;
    QString pads;
    int inputs = 0;
    for (const ExportQueue::AudioTrackMix& track : mix) {
        if (track.enabled) {
            const QString pad = QStringLiteral("[t%1]").arg(inputs++);
            graph << QStringLiteral("[0:a:%1]volume=%2dB%3")
                         .arg(track.stream).arg(track.gainDb, 0, 'f', 1).arg(pad);
            pads += pad;
        }
    }
    QString last = pads + QStringLiteral("amix=inputs=%1:duration=longest:normalize=0").arg(inputs);
    if (!audioFilter.isEmpty()) {
        last += QLatin1Char(',') + audioFilter;
    }
    graph << last + QStringLiteral("[mix]");
    args << QStringLiteral("-filter_complex") << graph.join(QLatin1Char(';'))
         << QStringLiteral("-map") << QStringLiteral("[mix]");
}

}

ExportQueue::ExportQueue(
    Database* db,
    LibraryModel* libraryModel,
    Thumbnailer* thumbnailer,
    ConfigManager* config,
    QObject* parent)
    : QObject(parent)
    , m_db(db)
    , m_libraryModel(libraryModel)
    , m_thumbnailer(thumbnailer)
    , m_config(config)
{
    m_probePool.setMaxThreadCount(1);
}

ExportQueue::~ExportQueue()
{
    m_shuttingDown = true;
    m_probePool.waitForDone();
    if (m_process) {
        if (m_process->state() != QProcess::NotRunning) {
            m_process->kill();
            m_process->waitForFinished(1500);
            if (isBusy()) {
                removePartialOutput(m_jobs.at(m_runningIndex));
            }
        }
        delete m_process;
        m_process = nullptr;
    }
}

void ExportQueue::setHardwareEncoderName(const QString& ffmpegEncoderName)
{
    m_hardwareEncoderName = ffmpegEncoderName.trimmed();
}

QString ExportQueue::hardwareEncoderName() const
{
    return m_hardwareEncoderName;
}

bool ExportQueue::isBusy() const
{
    return m_runningIndex >= 0 && m_runningIndex < m_jobs.size();
}

int ExportQueue::activeCount() const
{
    int count = 0;
    for (const Job& job : m_jobs) {
        if (job.status == JobStatus::Queued || job.status == JobStatus::Running) {
            ++count;
        }
    }
    return count;
}

double ExportQueue::currentProgress() const
{
    if (m_runningIndex < 0 || m_runningIndex >= m_jobs.size()) {
        return 0.0;
    }
    return m_jobs.at(m_runningIndex).progress;
}

QString ExportQueue::currentJobTitle() const
{
    if (m_runningIndex < 0 || m_runningIndex >= m_jobs.size()) {
        return {};
    }
    return m_jobs.at(m_runningIndex).title;
}

ExportQueue::TargetSizePlan ExportQueue::computeTargetSizePlan(
    double targetSizeMb,
    double durationSec,
    int audioBitrateKbps)
{
    TargetSizePlan plan;
    const double safeMb = std::max(1.0, targetSizeMb);
    const double safeDuration = std::max(0.25, durationSec);
    const double totalKbps = (safeMb * 1024.0 * 8.0 * kMuxShare) / safeDuration;
    const int effectiveAudio = (totalKbps < 900.0) ? std::min(audioBitrateKbps, kLowestAudioKbps) : audioBitrateKbps;

    plan.audioBitrateKbps = effectiveAudio;
    plan.videoBitrateKbps = std::max(kLowestVideoKbps, static_cast<int>(std::floor(totalKbps)) - effectiveAudio);

    if (plan.videoBitrateKbps < 1200) {
        plan.targetWidth = 1280;
        plan.targetHeight = 720;
        plan.targetFps = 30;
        plan.smartDownscaled = true;
    } else if (plan.videoBitrateKbps < 2500) {
        plan.targetWidth = 1280;
        plan.targetHeight = 720;
        plan.targetFps = 60;
        plan.smartDownscaled = true;
    }

    return plan;
}

QVariantMap ExportQueue::sizeRange(
    qint64 fileSizeBytes, qint64 fullMs, qint64 partMs, double outputSec, bool audioMuted)
{
    constexpr double kMb = 1024.0 * 1024.0;
    const double share = fullMs > 0 ? std::clamp(static_cast<double>(partMs) / static_cast<double>(fullMs), 0.0, 1.0) : 1.0;
    const double sourceMb = static_cast<double>(fileSizeBytes) / kMb * share;
    const double lowestKbps = kLowestVideoKbps + (audioMuted ? 0 : kLowestAudioKbps);
    const double leastMb = std::ceil(lowestKbps * std::max(0.25, outputSec) / (1024.0 * 8.0 * kMuxShare));
    return {
        {QStringLiteral("sourceMb"), sourceMb},
        {QStringLiteral("leastMb"), std::max(1.0, leastMb)},
        {QStringLiteral("mostMb"), std::max({1.0, leastMb, std::ceil(sourceMb * kReencodeRoom)})},
    };
}

QVariantMap ExportQueue::previewTargetSizePlan(double targetSizeMb, double durationSec, bool audioMuted) const
{
    const TargetSizePlan plan = computeTargetSizePlan(targetSizeMb, durationSec, audioMuted ? 0 : 128);
    QString summary;
    if (plan.smartDownscaled) {
        summary = QStringLiteral("%1 kbps · 720p%2")
                      .arg(plan.videoBitrateKbps)
                      .arg(plan.targetFps);
    } else {
        summary = tr("%1 kbps · Orijinal").arg(plan.videoBitrateKbps);
    }

    return {
        {QStringLiteral("videoBitrateKbps"), plan.videoBitrateKbps},
        {QStringLiteral("audioBitrateKbps"), plan.audioBitrateKbps},
        {QStringLiteral("targetHeight"), plan.targetHeight},
        {QStringLiteral("targetFps"), plan.targetFps},
        {QStringLiteral("smartDownscaled"), plan.smartDownscaled},
        {QStringLiteral("summaryText"), summary},
    };
}

QString ExportQueue::buildOutputPath(const QString& sourcePath, const QString& suffix, const QString& ext) const
{
    const QFileInfo fi(sourcePath);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString baseDir = (m_config && !m_config->outputDirectory().trimmed().isEmpty())
        ? m_config->outputDirectory()
        : fi.absolutePath();
    QDir dir(QDir(baseDir).filePath(QStringLiteral("Exports")));
    if (!dir.exists()) {
        dir.mkpath(QStringLiteral("."));
    }
    const auto taken = [this](const QString& path) {
        return QFileInfo::exists(path) ||
            std::any_of(m_jobs.cbegin(), m_jobs.cend(), [&path](const Job& job) {
                return job.outputPath == path &&
                    (job.status == JobStatus::Queued || job.status == JobStatus::Running);
            });
    };
    const QString base = QStringLiteral("%1_%2_%3").arg(fi.completeBaseName(), suffix, stamp);
    QString path = dir.filePath(base + QLatin1Char('.') + ext);
    for (int n = 2; taken(path); ++n) {
        path = dir.filePath(QStringLiteral("%1_%2.%3").arg(base).arg(n).arg(ext));
    }
    return path;
}

int ExportQueue::enqueueLosslessTrim(
    qint64 mediaId,
    qint64 startMs,
    qint64 endMs,
    const QString& explicitOutputPath,
    double playbackSpeed,
    double audioVolumePct,
    bool audioMuted,
    bool useGpuFast,
    const QRect& cropRect,
    const QVariantList& audioTracks)
{
    if (!m_db || !m_db->isOpen() || mediaId <= 0) {
        return 0;
    }
    const std::optional<MediaItem> srcOpt = m_db->getById(mediaId);
    const QFileInfo srcInfo(srcOpt ? srcOpt->filePath : QString());
    if (!srcOpt || !srcInfo.exists() || srcInfo.size() <= 0) {
        return 0;
    }

    const qint64 durMs = std::max<qint64>(1000, srcOpt->durationMs);
    const qint64 clampedStart = std::max<qint64>(0, startMs);
    const qint64 effectiveEnd = (endMs > clampedStart + 100) ? endMs : durMs;

    const double speed = std::clamp(playbackSpeed, 0.25, 2.0);
    const double volPct = std::clamp(audioVolumePct, 0.0, 100.0);
    const QList<AudioTrackMix> mix = parseAudioMix(audioTracks);
    const bool muted = audioMuted || volPct <= 0.5 || isSilentMix(mix);
    const bool modifiedAudioOrSpeed =
        std::abs(speed - 1.0) >= 0.01 || muted || std::abs(volPct - 100.0) >= 0.5 ||
        !mix.isEmpty() || !cropRect.isEmpty();

    const QString srcExt = QFileInfo(srcOpt->filePath).suffix().toLower();
    const QString outExt = (srcExt == QStringLiteral("mkv")) ? QStringLiteral("mkv") : QStringLiteral("mp4");

    Job job;
    job.id = m_nextJobId++;
    job.sourceMediaId = srcOpt->id;
    job.sourcePath = srcOpt->filePath;
    job.outputPath = explicitOutputPath.isEmpty()
        ? buildOutputPath(srcOpt->filePath, QStringLiteral("trim"), outExt)
        : explicitOutputPath;
    job.title = modifiedAudioOrSpeed
        ? tr("Kırp ve Uygula · %1").arg(srcOpt->fileName)
        : tr("Kayıpsız Kırp · %1").arg(srcOpt->fileName);
    job.gameName = srcOpt->gameName;
    job.mode = ExportMode::LosslessTrim;
    job.startMs = clampedStart;
    job.endMs = effectiveEnd;
    job.useGpuFast = useGpuFast && !m_hardwareEncoderName.isEmpty();
    job.playbackSpeed = speed;
    job.audioVolumePct = volPct;
    job.audioMuted = muted;
    job.audioMix = mix;
    job.cropRect = cropRect;
    job.srcWidth = srcOpt->width > 0 ? srcOpt->width : 1920;
    job.srcHeight = srcOpt->height > 0 ? srcOpt->height : 1080;
    job.totalPasses = 1;

    return addJob(std::move(job));
}

int ExportQueue::enqueueTargetSizeExport(
    qint64 mediaId,
    qint64 startMs,
    qint64 endMs,
    double targetSizeMb,
    bool useGpuFast,
    const QRect& cropRect,
    const QString& explicitOutputPath,
    double playbackSpeed,
    double audioVolumePct,
    bool audioMuted,
    const QVariantList& audioTracks)
{
    if (!m_db || !m_db->isOpen() || mediaId <= 0) {
        return 0;
    }
    const std::optional<MediaItem> srcOpt = m_db->getById(mediaId);
    const QFileInfo srcInfo(srcOpt ? srcOpt->filePath : QString());
    if (!srcOpt || !srcInfo.exists() || srcInfo.size() <= 0) {
        return 0;
    }

    const qint64 durMs = std::max<qint64>(1000, srcOpt->durationMs);
    const qint64 clampedStart = std::max<qint64>(0, startMs);
    const qint64 effectiveEnd = (endMs > clampedStart + 100) ? endMs : durMs;

    const bool actuallyUseGpu = useGpuFast && !m_hardwareEncoderName.isEmpty();
    const double speed = std::clamp(playbackSpeed, 0.25, 2.0);
    const double volPct = std::clamp(audioVolumePct, 0.0, 100.0);
    const QList<AudioTrackMix> mix = parseAudioMix(audioTracks);
    const bool muted = audioMuted || volPct <= 0.5 || isSilentMix(mix);

    // More than the clip already weighs would only make the file bigger, not better.
    const qint64 fullMs = std::max(durMs, effectiveEnd);
    const qint64 partMs = std::max<qint64>(100, effectiveEnd - clampedStart);
    const QVariantMap range = sizeRange(
        srcInfo.size(), fullMs, partMs, static_cast<double>(partMs) / 1000.0 / speed, muted);
    targetSizeMb = std::min(targetSizeMb, range.value(QStringLiteral("mostMb")).toDouble());

    Job job;
    job.id = m_nextJobId++;
    job.sourceMediaId = srcOpt->id;
    job.sourcePath = srcOpt->filePath;
    job.outputPath = explicitOutputPath.isEmpty()
        ? buildOutputPath(srcOpt->filePath, QStringLiteral("%1mb").arg(static_cast<int>(std::round(targetSizeMb))), QStringLiteral("mp4"))
        : explicitOutputPath;
    job.title = tr("Hedef Boyut (%1 MB) · %2").arg(QString::number(targetSizeMb, 'g', 3), srcOpt->fileName);
    job.gameName = srcOpt->gameName;
    job.mode = ExportMode::TargetSizeMp4;
    job.startMs = clampedStart;
    job.endMs = effectiveEnd;
    job.targetSizeMb = std::max(1.0, targetSizeMb);
    job.useGpuFast = actuallyUseGpu;
    job.playbackSpeed = speed;
    job.audioVolumePct = volPct;
    job.audioMuted = muted;
    job.audioMix = mix;
    job.cropRect = cropRect;
    job.srcWidth = srcOpt->width > 0 ? srcOpt->width : 1920;
    job.srcHeight = srcOpt->height > 0 ? srcOpt->height : 1080;
    job.totalPasses = actuallyUseGpu ? 1 : 2;
    if (!actuallyUseGpu) {
        job.passLogDir = std::make_shared<QTemporaryDir>();
    }

    return addJob(std::move(job));
}

int ExportQueue::enqueueAnimatedExport(
    qint64 mediaId,
    qint64 startMs,
    qint64 endMs,
    const QString& format,
    int maxWidth,
    int fps,
    const QRect& cropRect,
    const QString& explicitOutputPath,
    double playbackSpeed)
{
    if (!m_db || !m_db->isOpen() || mediaId <= 0) {
        return 0;
    }
    const std::optional<MediaItem> srcOpt = m_db->getById(mediaId);
    const QFileInfo srcInfo(srcOpt ? srcOpt->filePath : QString());
    if (!srcOpt || !srcInfo.exists() || srcInfo.size() <= 0) {
        return 0;
    }

    const qint64 durMs = std::max<qint64>(1000, srcOpt->durationMs);
    const qint64 clampedStart = std::max<qint64>(0, startMs);
    const qint64 effectiveEnd = (endMs > clampedStart + 100) ? endMs : durMs;

    const bool isGif = (format.trimmed().toLower() == QStringLiteral("gif"));
    const QString ext = isGif ? QStringLiteral("gif") : QStringLiteral("webp");

    Job job;
    job.id = m_nextJobId++;
    job.sourceMediaId = srcOpt->id;
    job.sourcePath = srcOpt->filePath;
    job.outputPath = explicitOutputPath.isEmpty()
        ? buildOutputPath(srcOpt->filePath, ext, ext)
        : explicitOutputPath;
    job.title = QStringLiteral("%1 · %2").arg(ext.toUpper(), srcOpt->fileName);
    job.gameName = srcOpt->gameName;
    job.mode = isGif ? ExportMode::AnimatedGif : ExportMode::AnimatedWebp;
    job.startMs = clampedStart;
    job.endMs = effectiveEnd;
    job.playbackSpeed = std::clamp(playbackSpeed, 0.25, 2.0);
    job.cropRect = cropRect;
    job.maxWidth = std::clamp(maxWidth, 240, 1920);
    job.animatedFps = std::clamp(fps, 5, 30);
    job.srcWidth = srcOpt->width > 0 ? srcOpt->width : 1920;
    job.srcHeight = srcOpt->height > 0 ? srcOpt->height : 1080;
    job.totalPasses = isGif ? 2 : 1;
    if (isGif) {
        job.passLogDir = std::make_shared<QTemporaryDir>();
    }

    return addJob(std::move(job));
}

int ExportQueue::enqueueMerge(const QVariantList& mediaIds)
{
    if (!m_db || !m_db->isOpen()) {
        return 0;
    }
    Job job;
    qint64 largest = 0;
    bool sameGame = true;
    for (const QVariant& id : mediaIds) {
        const std::optional<MediaItem> source = m_db->getById(id.toLongLong());
        if (!source || source->mediaType == QStringLiteral("screenshot") || !QFileInfo::exists(source->filePath)) {
            continue;
        }
        if (job.mergePaths.isEmpty()) {
            job.gameName = source->gameName;
        }
        sameGame = sameGame && source->gameName == job.gameName;
        job.mergePaths.append(source->filePath);
        if (const qint64 area = static_cast<qint64>(source->width) * source->height; area > largest) {
            largest = area;
            job.srcWidth = source->width;
            job.srcHeight = source->height;
        }
    }
    if (job.mergePaths.size() < 2) {
        return 0;
    }
    if (!sameGame) {
        job.gameName.clear();
    }
    if (largest == 0) {
        job.srcWidth = 1920;
        job.srcHeight = 1080;
    }
    job.id = m_nextJobId++;
    job.sourcePath = job.mergePaths.first();
    job.outputPath = buildOutputPath(job.sourcePath, QStringLiteral("merge"), QStringLiteral("mp4"));
    job.title = tr("Birleştir · %1 klip").arg(job.mergePaths.size());
    job.mode = ExportMode::Merge;
    job.useGpuFast = !m_hardwareEncoderName.isEmpty();
    // One quick look at every clip, then the merge itself.
    job.totalPasses = static_cast<int>(job.mergePaths.size()) + 1;
    job.passLogDir = std::make_shared<QTemporaryDir>();

    return addJob(std::move(job));
}

ExportQueue::MergeSource ExportQueue::readMergeSource(const QByteArray& listing, const QString& log)
{
    MergeSource source;
    for (const QByteArray& line : listing.split('\n')) {
        if (line.startsWith("#extradata 0") || line.startsWith("#codec_id 0") || line.startsWith("#dimensions 0")) {
            source.signature += line.trimmed() + '\n';
        }
        source.hasAudio = source.hasAudio || line.startsWith("#media_type 1: audio");
    }
    static const QRegularExpression duration(QStringLiteral("Duration: (\\d+):(\\d+):(\\d+)\\.(\\d+)"));
    if (const auto match = duration.match(log); match.hasMatch()) {
        source.durationMs = ((match.captured(1).toLongLong() * 60 + match.captured(2).toLongLong()) * 60 +
                             match.captured(3).toLongLong()) * 1000 + match.captured(4).leftJustified(3, QLatin1Char('0')).toLongLong();
    }
    static const QRegularExpression rate(QStringLiteral("Video:.*?([\\d.]+) fps"));
    source.fps = rate.match(log).captured(1).toDouble();
    static const QRegularExpression pq(QStringLiteral("Video:[^\\n]*smpte2084"));
    source.hdr = pq.match(log).hasMatch();
    return source;
}

void ExportQueue::planMerge(Job& job)
{
    job.startMs = 0;
    job.endMs = 0;
    job.mergeCopy = job.passLogDir && job.passLogDir->isValid();
    const MergeSource& first = job.mergeSources.first();
    for (const MergeSource& source : std::as_const(job.mergeSources)) {
        job.endMs += source.durationMs;
        job.mergeCopy = job.mergeCopy && source.hasAudio && source.signature == first.signature &&
            source.signature.contains("#extradata") && std::abs(source.fps - first.fps) < 0.5;
    }
    if (!job.mergeCopy) {
        return;
    }
    QFile list(job.passLogDir->filePath(QStringLiteral("clips.txt")));
    job.mergeCopy = list.open(QIODevice::WriteOnly);
    for (const QString& path : std::as_const(job.mergePaths)) {
        QString quoted = path;
        quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
        list.write(QStringLiteral("file '%1'\n").arg(quoted).toUtf8());
    }
}

QStringList ExportQueue::buildMergeArguments(const Job& job) const
{
    if (job.passIndex < job.totalPasses) {
        return {QStringLiteral("-hide_banner"), QStringLiteral("-i"), job.mergePaths.at(job.passIndex - 1),
                QStringLiteral("-map"), QStringLiteral("0:v:0"), QStringLiteral("-map"), QStringLiteral("0:a:0?"),
                QStringLiteral("-c"), QStringLiteral("copy"), QStringLiteral("-t"), QStringLiteral("0.1"),
                QStringLiteral("-f"), QStringLiteral("framemd5"), QStringLiteral("-")};
    }

    QStringList args{QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-nostats"),
                     QStringLiteral("-progress"), QStringLiteral("pipe:1")};
    if (job.mergeCopy) {
        args << QStringLiteral("-f") << QStringLiteral("concat") << QStringLiteral("-safe") << QStringLiteral("0")
             << QStringLiteral("-i") << job.passLogDir->filePath(QStringLiteral("clips.txt"))
             << QStringLiteral("-map") << QStringLiteral("0:v:0") << QStringLiteral("-map") << QStringLiteral("0:a:0")
             << QStringLiteral("-c:v") << QStringLiteral("copy")
             << QStringLiteral("-af") << QStringLiteral("aresample=async=1");
    } else {
        const bool gpu = job.useGpuFast && !m_hardwareEncoderName.isEmpty();
        const bool vaapi = gpu && isVaapiEncoder(m_hardwareEncoderName);
        if (vaapi) {
            args << QStringLiteral("-vaapi_device") << vaapiDevicePath();
        }
        const int width = makeEvenDimension(job.srcWidth);
        const int height = makeEvenDimension(job.srcHeight);
        double fps = 30.0;
        for (const MergeSource& source : job.mergeSources) {
            fps = std::max(fps, std::min(source.fps, 240.0));
        }
        QStringList graph;
        QString pads;
        for (qsizetype i = 0; i < job.mergePaths.size(); ++i) {
            args << QStringLiteral("-i") << job.mergePaths.at(i);
            const QString colors = job.mergeSources.at(i).hdr ? hdr::toSdrVideoFilter() : QString();
            graph << QStringLiteral("[%1:v:0]scale=%2:%3:force_original_aspect_ratio=decrease,pad=%2:%3:-1:-1,setsar=1,"
                                    "fps=%4,")
                         .arg(i).arg(width).arg(height).arg(fps, 0, 'f', 3) +
                (colors.isEmpty() ? QString() : colors + QLatin1Char(',')) + QStringLiteral("format=yuv420p[v%1]").arg(i);
            const double seconds = static_cast<double>(job.mergeSources.at(i).durationMs) / 1000.0;
            graph << (job.mergeSources.at(i).hasAudio
                ? QStringLiteral("[%1:a:0]aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo[a%1]").arg(i)
                : QStringLiteral("anullsrc=r=48000:cl=stereo,atrim=duration=%2[a%1]").arg(i).arg(seconds, 0, 'f', 3));
            pads += QStringLiteral("[v%1][a%1]").arg(i);
        }
        QString joined = QStringLiteral("concat=n=%1:v=1:a=1[joined][a]").arg(job.mergePaths.size());
        graph << pads + joined;
        graph << (vaapi ? QStringLiteral("[joined]") + appendVaapiHwuploadFilter(QString()) + QStringLiteral("[v]")
                        : QStringLiteral("[joined]null[v]"));
        args << QStringLiteral("-filter_complex") << graph.join(QLatin1Char(';'))
             << QStringLiteral("-map") << QStringLiteral("[v]") << QStringLiteral("-map") << QStringLiteral("[a]");
        if (gpu) {
            args << QStringLiteral("-b:v") << QStringLiteral("20000k")
                 << QStringLiteral("-maxrate") << QStringLiteral("30000k")
                 << QStringLiteral("-bufsize") << QStringLiteral("40000k");
            appendHardwareEncoderArgs(args, m_hardwareEncoderName);
        } else {
            args << QStringLiteral("-c:v") << QStringLiteral("libx264") << QStringLiteral("-crf") << QStringLiteral("18")
                 << QStringLiteral("-preset") << QStringLiteral("veryfast")
                 << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
        }
    }
    args << QStringLiteral("-c:a") << QStringLiteral("aac") << QStringLiteral("-b:a") << QStringLiteral("192k")
         << QStringLiteral("-movflags") << QStringLiteral("+faststart") << job.outputPath;
    return args;
}

bool ExportQueue::cancelJob(int jobId)
{
    for (int i = 0; i < m_jobs.size(); ++i) {
        Job& job = m_jobs[i];
        if (job.id != jobId) {
            continue;
        }
        if (job.status == JobStatus::Queued) {
            job.status = JobStatus::Cancelled;
            job.passLogDir.reset();
            job.sourceHold.reset();
            emit stateChanged();
            emit jobCancelled(jobId);
            return true;
        }
        if (job.status == JobStatus::Running && m_runningIndex == i) {
            m_cancelRequested = true;
            if (m_process) {
                m_process->kill();
            }
            return true;
        }
    }
    return false;
}

bool ExportQueue::cancelActiveJob()
{
    if (m_runningIndex < 0 || m_runningIndex >= m_jobs.size()) {
        return false;
    }
    return cancelJob(m_jobs.at(m_runningIndex).id);
}

bool ExportQueue::waitForIdle(int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (activeCount() > 0 && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        if (m_process && m_process->state() != QProcess::NotRunning) {
            m_process->waitForFinished(25);
        }
    }
    QCoreApplication::processEvents();
    return activeCount() == 0;
}

int ExportQueue::addJob(Job job)
{
    QStringList held = job.mergePaths;
    if (!held.contains(job.sourcePath)) {
        held.append(job.sourcePath);
    }
    for (const QString& path : std::as_const(held)) {
        file_trash::hold(path);
    }
    job.sourceHold = std::shared_ptr<void>(nullptr, [held](void*) {
        for (const QString& path : held) {
            file_trash::release(path);
        }
    });
    const int id = job.id;
    constexpr int kKeptJobs = 32;
    while (m_jobs.size() >= kKeptJobs && m_runningIndex != 0 && m_jobs.first().status != JobStatus::Queued) {
        m_jobs.removeFirst();
        m_runningIndex = std::max(-1, m_runningIndex - 1);
    }
    m_jobs.append(std::move(job));
    emit stateChanged();
    startNextJob();
    return id;
}

void ExportQueue::startNextJob()
{
    if (m_shuttingDown || isBusy()) {
        return;
    }

    for (int i = 0; i < m_jobs.size(); ++i) {
        if (m_jobs[i].status == JobStatus::Queued) {
            m_runningIndex = i;
            Job& job = m_jobs[i];
            job.status = JobStatus::Running;
            job.passIndex = 1;
            job.progress = 0.0;
            m_cancelRequested = false;
            m_stderrTail.clear();
            emit jobStarted(job.id, job.title);
            emit stateChanged();
            launchCurrentPass();
            return;
        }
    }
    if (m_process) {
        m_process->disconnect(this);
        m_process->deleteLater();
        m_process = nullptr;
    }
    m_stdoutBuffer = {};
    m_probeOutput = {};
    m_probeLog = {};
}

QString ExportQueue::buildVideoFilter(const Job& job, const TargetSizePlan* plan) const
{
    QStringList filters;

    const double speed = std::clamp(job.playbackSpeed, 0.25, 2.0);
    if (std::abs(speed - 1.0) >= 0.01) {
        filters.append(QStringLiteral("setpts=(PTS-STARTPTS)/%1").arg(QString::number(speed, 'f', 4)));
    }

    if (hasEffectiveCrop(job)) {
        const int cw = makeEvenDimension(job.cropRect.width());
        const int ch = makeEvenDimension(job.cropRect.height());
        const int cx = std::clamp(makeEvenOffset(job.cropRect.x()), 0, std::max(0, job.srcWidth - cw));
        const int cy = std::clamp(makeEvenOffset(job.cropRect.y()), 0, std::max(0, job.srcHeight - ch));
        filters.append(QStringLiteral("crop=%1:%2:%3:%4").arg(cw).arg(ch).arg(cx).arg(cy));
    }

    if (job.mode == ExportMode::TargetSizeMp4 && plan && plan->smartDownscaled) {
        filters.append(QStringLiteral(
            "scale='if(gte(iw,ih),-2,min(720,trunc(iw/2)*2))':'if(gte(iw,ih),min(720,trunc(ih/2)*2),-2)':flags=lanczos"));
        if (plan->targetFps > 0) {
            filters.append(QStringLiteral("fps='min(%1,source_fps)'").arg(plan->targetFps));
        }
    } else if (job.mode == ExportMode::AnimatedWebp || job.mode == ExportMode::AnimatedGif) {
        filters.append(QStringLiteral("fps=%1").arg(job.animatedFps));
        filters.append(QStringLiteral("scale='min(%1,iw)':-2:flags=lanczos").arg(job.maxWidth));
    }

    if (const QString colors = job.hdr ? hdr::toSdrVideoFilter() : QString(); !colors.isEmpty()) {
        filters.append(colors);
    }

    return filters.join(QLatin1Char(','));
}

QStringList ExportQueue::buildArgumentsForCurrentPass(const Job& job) const
{
    if (job.mode == ExportMode::Merge) {
        return buildMergeArguments(job);
    }
    const qint64 durationMs = std::max<qint64>(250, job.endMs - job.startMs);
    const double speed = std::clamp(job.playbackSpeed, 0.25, 2.0);
    const bool speedChanged = std::abs(speed - 1.0) >= 0.01;
    const double volPct = std::clamp(job.audioVolumePct, 0.0, 100.0);
    const bool effectivelyMuted = job.audioMuted || volPct <= 0.5 || isSilentMix(job.audioMix);
    const bool reencodeVideo = speedChanged || hasEffectiveCrop(job);
    const bool volumeChanged = !effectivelyMuted && std::abs(volPct - 100.0) >= 0.5;
    const double trimDurationSec = static_cast<double>(durationMs) / 1000.0;
    const double outputDurationSec = std::max(0.1, trimDurationSec / speed);
    const QString audioFilter = effectivelyMuted ? QString() : buildAudioFilterChain(speed, volPct);

    const bool usesVaapi =
        job.useGpuFast &&
        isVaapiEncoder(m_hardwareEncoderName) &&
        ((job.mode == ExportMode::LosslessTrim && reencodeVideo) ||
         job.mode == ExportMode::TargetSizeMp4);

    QStringList args{
        QStringLiteral("-y"),
        QStringLiteral("-hide_banner"),
        QStringLiteral("-nostats"),
        QStringLiteral("-progress"), QStringLiteral("pipe:1"),
    };
    if (usesVaapi) {
        args << QStringLiteral("-vaapi_device") << vaapiDevicePath();
    }
    args << QStringLiteral("-ss") << formatSecondsArg(job.startMs)
         << QStringLiteral("-t") << formatSecondsArg(durationMs)
         << QStringLiteral("-i") << job.sourcePath;

    if (job.mode == ExportMode::LosslessTrim) {
        if (!reencodeVideo) {
            args << QStringLiteral("-map") << QStringLiteral("0:v:0");
            if (effectivelyMuted) {
                args << QStringLiteral("-an")
                     << QStringLiteral("-c:v") << QStringLiteral("copy");
            } else if (!job.audioMix.isEmpty()) {
                appendAudioSource(args, job.audioMix, audioFilter);
                args << QStringLiteral("-c:v") << QStringLiteral("copy")
                     << QStringLiteral("-c:a") << QStringLiteral("aac")
                     << QStringLiteral("-b:a") << QStringLiteral("192k");
            } else if (volumeChanged) {
                args << QStringLiteral("-map") << QStringLiteral("0:a?")
                     << QStringLiteral("-c:v") << QStringLiteral("copy")
                     << QStringLiteral("-c:a") << QStringLiteral("aac")
                     << QStringLiteral("-b:a") << QStringLiteral("192k")
                     << QStringLiteral("-af") << audioFilter;
            } else {
                args << QStringLiteral("-map") << QStringLiteral("0:a?")
                     << QStringLiteral("-c") << QStringLiteral("copy");
            }
            args << QStringLiteral("-avoid_negative_ts") << QStringLiteral("make_zero");
        } else {
            QString vf = buildVideoFilter(job, nullptr);
            if (usesVaapi) {
                vf = appendVaapiHwuploadFilter(vf);
            }
            if (!vf.isEmpty()) {
                args << QStringLiteral("-vf") << vf;
            }
            args << QStringLiteral("-map") << QStringLiteral("0:v:0");
            if (effectivelyMuted) {
                args << QStringLiteral("-an");
            } else {
                appendAudioSource(args, job.audioMix, audioFilter);
            }
            if (job.useGpuFast && !m_hardwareEncoderName.isEmpty()) {
                args << QStringLiteral("-b:v") << QStringLiteral("16000k")
                     << QStringLiteral("-maxrate") << QStringLiteral("24000k")
                     << QStringLiteral("-bufsize") << QStringLiteral("32000k");
                appendHardwareEncoderArgs(args, m_hardwareEncoderName);
            } else {
                args << QStringLiteral("-c:v") << QStringLiteral("libx264")
                     << QStringLiteral("-crf") << QStringLiteral("18")
                     << QStringLiteral("-preset") << QStringLiteral("veryfast")
                     << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
            }
            if (!effectivelyMuted) {
                args << QStringLiteral("-c:a") << QStringLiteral("aac")
                     << QStringLiteral("-b:a") << QStringLiteral("192k");
            }
        }
        if (job.outputPath.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive)) {
            args << QStringLiteral("-movflags") << QStringLiteral("+faststart");
        }
        args << job.outputPath;
        return args;
    }

    if (job.mode == ExportMode::TargetSizeMp4) {
        const TargetSizePlan plan = computeTargetSizePlan(
            job.targetSizeMb,
            outputDurationSec,
            effectivelyMuted ? 0 : 128);
        QString vf = buildVideoFilter(job, &plan);
        if (usesVaapi) {
            vf = appendVaapiHwuploadFilter(vf);
        }
        if (!vf.isEmpty()) {
            args << QStringLiteral("-vf") << vf;
        }

        const QString vBitrate = QStringLiteral("%1k").arg(plan.videoBitrateKbps);
        const QString aBitrate = QStringLiteral("%1k").arg(plan.audioBitrateKbps);

        if (job.useGpuFast && !m_hardwareEncoderName.isEmpty()) {
            args << QStringLiteral("-map") << QStringLiteral("0:v:0");
            if (effectivelyMuted) {
                args << QStringLiteral("-an");
            } else {
                appendAudioSource(args, job.audioMix, audioFilter);
            }
            args << QStringLiteral("-b:v") << vBitrate
                 << QStringLiteral("-maxrate") << QStringLiteral("%1k").arg(static_cast<int>(plan.videoBitrateKbps * 1.25))
                 << QStringLiteral("-bufsize") << QStringLiteral("%1k").arg(plan.videoBitrateKbps * 2);
            appendHardwareEncoderArgs(args, m_hardwareEncoderName);
            if (!effectivelyMuted) {
                args << QStringLiteral("-c:a") << QStringLiteral("aac")
                     << QStringLiteral("-b:a") << aBitrate;
            }
            args << QStringLiteral("-movflags") << QStringLiteral("+faststart")
                 << job.outputPath;
            return args;
        }

        const QString passLogPrefix = job.passLogDir
            ? job.passLogDir->filePath(QStringLiteral("fragman_pass"))
            : QDir::temp().filePath(QStringLiteral("fragman_pass_%1").arg(job.id));

        if (job.passIndex == 1) {
            args << QStringLiteral("-map") << QStringLiteral("0:v:0")
                 << QStringLiteral("-c:v") << QStringLiteral("libx264")
                 << QStringLiteral("-preset") << QStringLiteral("medium")
                 << QStringLiteral("-b:v") << vBitrate
                 << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
                 << QStringLiteral("-pass") << QStringLiteral("1")
                 << QStringLiteral("-passlogfile") << passLogPrefix
                 << QStringLiteral("-an")
                 << QStringLiteral("-f") << QStringLiteral("null")
                 << nullSinkPath();
        } else {
            args << QStringLiteral("-map") << QStringLiteral("0:v:0");
            if (effectivelyMuted) {
                args << QStringLiteral("-an");
            } else {
                appendAudioSource(args, job.audioMix, audioFilter);
            }
            args << QStringLiteral("-c:v") << QStringLiteral("libx264")
                 << QStringLiteral("-preset") << QStringLiteral("medium")
                 << QStringLiteral("-b:v") << vBitrate
                 << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
                 << QStringLiteral("-pass") << QStringLiteral("2")
                 << QStringLiteral("-passlogfile") << passLogPrefix;
            if (!effectivelyMuted) {
                args << QStringLiteral("-c:a") << QStringLiteral("aac")
                     << QStringLiteral("-b:a") << aBitrate;
            }
            args << QStringLiteral("-movflags") << QStringLiteral("+faststart")
                 << job.outputPath;
        }
        return args;
    }

    if (job.mode == ExportMode::AnimatedWebp) {
        const QString vf = buildVideoFilter(job, nullptr);
        args << QStringLiteral("-vf") << vf
             << QStringLiteral("-vcodec") << QStringLiteral("libwebp_anim")
             << QStringLiteral("-loop") << QStringLiteral("0")
             << QStringLiteral("-preset") << QStringLiteral("default")
             << QStringLiteral("-q:v") << QStringLiteral("72")
             << QStringLiteral("-an")
             << job.outputPath;
        return args;
    }

    const QString vf = buildVideoFilter(job, nullptr);
    const QString palettePath = job.passLogDir
        ? job.passLogDir->filePath(QStringLiteral("palette.png"))
        : QDir::temp().filePath(QStringLiteral("fragman_palette_%1.png").arg(job.id));
    if (job.passIndex == 1) {
        args << QStringLiteral("-an")
             << QStringLiteral("-vf") << vf + QStringLiteral(",palettegen=stats_mode=diff")
             << QStringLiteral("-frames:v") << QStringLiteral("1")
             << QStringLiteral("-update") << QStringLiteral("1")
             << palettePath;
    } else {
        args << QStringLiteral("-i") << palettePath
             << QStringLiteral("-an")
             << QStringLiteral("-lavfi")
             << QStringLiteral("[0:v]%1[v];[v][1:v]paletteuse=dither=bayer:bayer_scale=3").arg(vf)
             << QStringLiteral("-loop") << QStringLiteral("0")
             << job.outputPath;
    }
    return args;
}

void ExportQueue::launchCurrentPass()
{
    if (m_runningIndex < 0 || m_runningIndex >= m_jobs.size()) {
        return;
    }

    // Whoever added the job gets its number first and hears of a failure after that.
    const int jobId = m_jobs.at(m_runningIndex).id;
    const QString ffmpeg = Thumbnailer::resolveFfmpegExecutable();
    if (ffmpeg.isEmpty()) {
        QMetaObject::invokeMethod(this, [this, jobId]() {
            if (isBusy() && m_jobs.at(m_runningIndex).id == jobId) {
                failCurrentJob(tr("FFmpeg yürütücüsü bulunamadı."));
            }
        }, Qt::QueuedConnection);
        return;
    }

    if (m_process) {
        m_process->disconnect(this);
        m_process->deleteLater();
        m_process = nullptr;
    }
    const Job& job = m_jobs.at(m_runningIndex);
    if (job.passIndex != 1 || job.mode == ExportMode::Merge) {
        launchProcess(ffmpeg);
        return;
    }
    m_probePool.start([this, jobId, ffmpeg, source = job.sourcePath]() {
        const bool hdr = Thumbnailer::probeVideo(source).hdr;
        QMetaObject::invokeMethod(this, [this, jobId, ffmpeg, hdr]() {
            if (!isBusy() || m_jobs.at(m_runningIndex).id != jobId) {
                return;
            }
            if (m_cancelRequested) {
                finishCancelledJob();
                return;
            }
            m_jobs[m_runningIndex].hdr = hdr;
            launchProcess(ffmpeg);
        }, Qt::QueuedConnection);
    });
}

void ExportQueue::launchProcess(const QString& ffmpeg)
{
    const Job& job = m_jobs.at(m_runningIndex);
    QDir().mkpath(QFileInfo(job.outputPath).absolutePath());

    m_stdoutBuffer.clear();
    m_probeOutput.clear();
    m_probeLog.clear();
    m_process = new QProcess(this);
    m_process->setProcessEnvironment(Thumbnailer::childEnvironment(ffmpeg));
#ifdef Q_OS_WIN
    m_process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS;
    });
#endif
    connect(m_process, &QProcess::started, this, &ExportQueue::applyLowPriorityToProcess);
    connect(m_process, &QProcess::readyReadStandardOutput, this, &ExportQueue::handleProcessReadyRead);
    connect(m_process, &QProcess::readyReadStandardError, this, &ExportQueue::handleProcessReadyRead);
    connect(m_process, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus exitStatus) {
        handleProcessFinished(exitCode, static_cast<int>(exitStatus));
    });
    connect(m_process, &QProcess::errorOccurred, this, [this, process = m_process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && process == m_process) {
            failCurrentJob(tr("FFmpeg başlatılamadı: %1").arg(process->errorString()));
        }
    }, Qt::QueuedConnection);
    m_process->start(ffmpeg, buildArgumentsForCurrentPass(job));
}

void ExportQueue::applyLowPriorityToProcess()
{
    if (!m_process) {
        return;
    }
    const qint64 pid = m_process->processId();
    if (pid <= 0) {
        return;
    }

#ifdef Q_OS_WIN
    HANDLE procHandle = OpenProcess(PROCESS_SET_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (procHandle) {
        SetPriorityClass(procHandle, BELOW_NORMAL_PRIORITY_CLASS);
        CloseHandle(procHandle);
    }
#elif defined(Q_OS_UNIX)
    setpriority(PRIO_PROCESS, static_cast<id_t>(pid), 10);
#endif
}

void ExportQueue::handleProcessReadyRead()
{
    if (!m_process || m_runningIndex < 0 || m_runningIndex >= m_jobs.size()) {
        return;
    }

    const QByteArray errChunk = m_process->readAllStandardError();
    const bool probing = m_jobs.at(m_runningIndex).mode == ExportMode::Merge &&
        m_jobs.at(m_runningIndex).passIndex < m_jobs.at(m_runningIndex).totalPasses;
    if (probing) {
        m_probeLog += QString::fromUtf8(errChunk);
        m_probeOutput += m_process->readAllStandardOutput();
    }
    if (!errChunk.isEmpty()) {
        m_stderrTail.append(QString::fromUtf8(errChunk));
        if (m_stderrTail.size() > 2048) {
            m_stderrTail = m_stderrTail.right(2048);
        }
    }

    m_stdoutBuffer += m_process->readAllStandardOutput();
    const qsizetype lastNewline = m_stdoutBuffer.lastIndexOf('\n');
    if (lastNewline < 0) {
        return;
    }
    const QString stdoutText = QString::fromUtf8(m_stdoutBuffer.first(lastNewline));
    m_stdoutBuffer.remove(0, lastNewline + 1);

    Job& job = m_jobs[m_runningIndex];
    const double speed = std::clamp(job.playbackSpeed, 0.25, 2.0);
    const qint64 totalUs = std::max<qint64>(
        100000,
        qRound64((static_cast<double>(std::max<qint64>(250, job.endMs - job.startMs)) / speed) * 1000.0));
    const QStringList lines = stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    bool updated = false;

    for (const QString& line : lines) {
        if (line.startsWith(QStringLiteral("out_time_us="))) {
            bool ok = false;
            const qint64 outUs = line.mid(12).trimmed().toLongLong(&ok);
            if (ok && outUs >= 0) {
                const double passFrac = std::clamp(static_cast<double>(outUs) / static_cast<double>(totalUs), 0.0, 1.0);
                if (job.totalPasses == 2) {
                    job.progress = (job.passIndex == 1) ? (passFrac * 0.45) : (0.45 + passFrac * 0.55);
                } else {
                    job.progress = passFrac;
                }
                updated = true;
            }
        }
    }

    if (updated) {
        emit stateChanged();
    }
}

void ExportQueue::handleProcessFinished(int exitCode, int exitStatus)
{
    if (m_shuttingDown || m_runningIndex < 0 || m_runningIndex >= m_jobs.size()) {
        return;
    }

    handleProcessReadyRead();
    Job& job = m_jobs[m_runningIndex];

    if (m_cancelRequested) {
        removePartialOutput(job);
        finishCancelledJob();
        return;
    }

    if (job.mode == ExportMode::Merge && job.passIndex < job.totalPasses) {
        const MergeSource source = readMergeSource(m_probeOutput, m_probeLog);
        if (source.signature.isEmpty()) {
            failCurrentJob(tr("%1 okunamadı.").arg(QFileInfo(job.mergePaths.at(job.passIndex - 1)).fileName()));
            return;
        }
        job.mergeSources.append(source);
        if (++job.passIndex == job.totalPasses) {
            planMerge(job);
        }
        launchCurrentPass();
        return;
    }

    const bool normalOk = (exitStatus == static_cast<int>(QProcess::NormalExit)) && (exitCode == 0);
    if (!normalOk && job.mode == ExportMode::Merge && (job.mergeCopy || job.useGpuFast)) {
        // Copying failed: encode instead. The graphics card failed: use the processor.
        if (!job.mergeCopy) {
            job.useGpuFast = false;
        }
        job.mergeCopy = false;
        job.progress = 0.0;
        m_stderrTail.clear();
        launchCurrentPass();
        return;
    }
    if (!normalOk) {
        const bool actuallyUsedGpu =
            job.useGpuFast &&
            (job.mode == ExportMode::TargetSizeMp4 ||
             (job.mode == ExportMode::LosslessTrim &&
              (std::abs(job.playbackSpeed - 1.0) >= 0.01 || hasEffectiveCrop(job))));
        if (actuallyUsedGpu) {
            job.useGpuFast = false;
            job.totalPasses = (job.mode == ExportMode::TargetSizeMp4) ? 2 : 1;
            job.passIndex = 1;
            job.progress = 0.0;
            if (job.mode == ExportMode::TargetSizeMp4) {
                job.passLogDir = std::make_shared<QTemporaryDir>();
            }
            m_stderrTail.clear();
            emit stateChanged();
            launchCurrentPass();
            return;
        }
        removePartialOutput(job);
        failCurrentJob(m_stderrTail.trimmed().isEmpty()
                           ? tr("FFmpeg çıkış kodu: %1").arg(exitCode)
                           : m_stderrTail.trimmed().right(240));
        return;
    }

    if (job.passIndex < job.totalPasses) {
        job.passIndex++;
        emit stateChanged();
        launchCurrentPass();
        return;
    }

    finalizeCompletedJob(job);
}

void ExportQueue::finishCancelledJob()
{
    Job& job = m_jobs[m_runningIndex];
    job.status = JobStatus::Cancelled;
    job.passLogDir.reset();
    job.sourceHold.reset();
    const int jobId = job.id;
    m_runningIndex = -1;
    emit stateChanged();
    emit jobCancelled(jobId);
    startNextJob();
}

void ExportQueue::removePartialOutput(const Job& job)
{
    if (QFileInfo(job.outputPath) != QFileInfo(job.sourcePath)) {
        QFile::remove(job.outputPath);
    }
}

void ExportQueue::finalizeCompletedJob(Job& job)
{
    const QFileInfo outInfo(job.outputPath);
    if (!outInfo.exists() || outInfo.size() <= 0) {
        failCurrentJob(tr("Dışa aktarma çıktı dosyası oluşturulamadı."));
        return;
    }

    job.progress = 1.0;
    job.status = JobStatus::Completed;
    job.passLogDir.reset();
    job.sourceHold.reset();
    m_lastOutputPath = outInfo.absoluteFilePath();

    if (m_db && m_db->isOpen()) {
        MediaItem item;
        item.filePath = outInfo.absoluteFilePath();
        item.fileName = outInfo.fileName();
        item.mediaType = QStringLiteral("clip");
        item.gameName = job.gameName;
        item.createdAtMs = QDateTime::currentMSecsSinceEpoch();
        const double speed = std::clamp(job.playbackSpeed, 0.25, 2.0);
        const bool effectivelyMuted = job.audioMuted || job.audioVolumePct <= 0.5;
        item.durationMs = std::max<qint64>(
            100,
            qRound64(static_cast<double>(std::max<qint64>(250, job.endMs - job.startMs)) / speed));
        item.fileSizeBytes = outInfo.size();

        const int baseW = hasEffectiveCrop(job) ? makeEvenDimension(job.cropRect.width()) : job.srcWidth;
        const int baseH = hasEffectiveCrop(job) ? makeEvenDimension(job.cropRect.height()) : job.srcHeight;
        item.width = baseW;
        item.height = baseH;
        if (job.mode == ExportMode::TargetSizeMp4) {
            const TargetSizePlan plan = computeTargetSizePlan(
                job.targetSizeMb,
                static_cast<double>(item.durationMs) / 1000.0,
                effectivelyMuted ? 0 : 128);
            const int shortSide = std::min(baseW, baseH);
            if (plan.smartDownscaled && shortSide > 720) {
                item.width = makeEvenDimension(qRound(baseW * 720.0 / shortSide));
                item.height = makeEvenDimension(qRound(baseH * 720.0 / shortSide));
            }
        } else if (job.mode == ExportMode::AnimatedWebp || job.mode == ExportMode::AnimatedGif) {
            item.width = std::min(job.maxWidth, baseW);
            item.height = (baseW > 0) ? makeEvenDimension(item.width * baseH / baseW) : 540;
        }

        const qint64 newId = m_db->upsertMedia(item);
        if (const auto source = m_db->getByPath(job.sourcePath); source && job.mode != ExportMode::Merge) {
            m_db->assignAudioPrograms(item.createdAtMs, item.createdAtMs, source->audioPrograms);
        }
        if (newId > 0 && m_thumbnailer) {
            m_thumbnailer->requestThumbnail(newId, item.filePath, item.mediaType);
        }
    }

    if (m_libraryModel) {
        m_libraryModel->reload();
    }

    const int completedId = job.id;
    const QString outPath = m_lastOutputPath;
    m_runningIndex = -1;
    emit stateChanged();
    emit jobCompleted(completedId, outPath);
    startNextJob();
}

void ExportQueue::failCurrentJob(const QString& message)
{
    if (m_runningIndex < 0 || m_runningIndex >= m_jobs.size()) {
        return;
    }

    Job& job = m_jobs[m_runningIndex];
    job.status = JobStatus::Failed;
    job.errorText = message;
    job.passLogDir.reset();
    job.sourceHold.reset();
    const int failedId = job.id;
    m_runningIndex = -1;
    emit stateChanged();
    emit jobFailed(failedId, message);
    startNextJob();
}

}
