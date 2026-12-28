#pragma once

#include <QList>
#include <QObject>
#include <QRect>
#include <QString>
#include <QThreadPool>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

class QProcess;

namespace fragman {

class ConfigManager;
class Database;
class LibraryModel;
class Thumbnailer;

class ExportQueue : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool busy READ isBusy NOTIFY stateChanged)
    Q_PROPERTY(double currentProgress READ currentProgress NOTIFY stateChanged)
    Q_PROPERTY(QString currentJobTitle READ currentJobTitle NOTIFY stateChanged)

public:
    enum class ExportMode {
        LosslessTrim = 0,
        TargetSizeMp4 = 1,
        AnimatedWebp = 2,
        AnimatedGif = 3,
        Merge = 4
    };
    Q_ENUM(ExportMode)

    enum class JobStatus {
        Queued = 0,
        Running = 1,
        Completed = 2,
        Failed = 3,
        Cancelled = 4
    };
    Q_ENUM(JobStatus)

    struct TargetSizePlan {
        int videoBitrateKbps = 250;
        int audioBitrateKbps = 128;
        int targetWidth = 0;
        int targetHeight = 0;
        int targetFps = 0;
        bool smartDownscaled = false;
    };

    struct AudioTrackMix {
        int stream = 0;
        bool enabled = true;
        double gainDb = 0.0;
    };

    struct MergeSource {
        QByteArray signature;
        qint64 durationMs = 0;
        double fps = 0.0;
        bool hasAudio = false;
        bool hdr = false;
    };

    struct Job {
        int id = 0;
        qint64 sourceMediaId = 0;
        QString sourcePath;
        QString outputPath;
        QString title;
        QString gameName;
        ExportMode mode = ExportMode::LosslessTrim;
        JobStatus status = JobStatus::Queued;
        qint64 startMs = 0;
        qint64 endMs = 0;
        double targetSizeMb = 20.0;
        bool useGpuFast = false;
        double playbackSpeed = 1.0;
        double audioVolumePct = 100.0;
        bool audioMuted = false;
        QList<AudioTrackMix> audioMix;
        QRect cropRect;
        int maxWidth = 960;
        int animatedFps = 15;
        int srcWidth = 0;
        int srcHeight = 0;
        // Encoding again turns HDR clips into ordinary colours, most places show HDR files washed out.
        bool hdr = false;
        int passIndex = 0;
        int totalPasses = 1;
        double progress = 0.0;
        QString errorText;
        QStringList mergePaths;
        QList<MergeSource> mergeSources;
        // Joins the encoded picture as it is, possible when all clips were recorded the same way.
        bool mergeCopy = false;
        std::shared_ptr<QTemporaryDir> passLogDir;
        // Keeps the clips from being deleted or moved until the job is over.
        std::shared_ptr<void> sourceHold;
    };

    explicit ExportQueue(
        Database* db,
        LibraryModel* libraryModel,
        Thumbnailer* thumbnailer,
        ConfigManager* config,
        QObject* parent = nullptr);
    ~ExportQueue() override;

    void setHardwareEncoderName(const QString& ffmpegEncoderName);
    QString hardwareEncoderName() const;

    bool isBusy() const;
    int activeCount() const;
    double currentProgress() const;
    QString currentJobTitle() const;

    static TargetSizePlan computeTargetSizePlan(
        double targetSizeMb,
        double durationSec,
        int audioBitrateKbps = 128);

    Q_INVOKABLE QVariantMap previewTargetSizePlan(
        double targetSizeMb,
        double durationSec,
        bool audioMuted = false) const;

    // Smallest and largest size in MB that make sense for the part of a clip, 0 when unknown.
    Q_INVOKABLE static QVariantMap sizeRange(
        qint64 fileSizeBytes, qint64 fullMs, qint64 partMs, double outputSec, bool audioMuted);

    Q_INVOKABLE int enqueueLosslessTrim(
        qint64 mediaId,
        qint64 startMs,
        qint64 endMs,
        const QString& explicitOutputPath = {},
        double playbackSpeed = 1.0,
        double audioVolumePct = 100.0,
        bool audioMuted = false,
        bool useGpuFast = false,
        const QRect& cropRect = {},
        const QVariantList& audioTracks = {});

    Q_INVOKABLE int enqueueTargetSizeExport(
        qint64 mediaId,
        qint64 startMs,
        qint64 endMs,
        double targetSizeMb,
        bool useGpuFast = false,
        const QRect& cropRect = {},
        const QString& explicitOutputPath = {},
        double playbackSpeed = 1.0,
        double audioVolumePct = 100.0,
        bool audioMuted = false,
        const QVariantList& audioTracks = {});

    Q_INVOKABLE int enqueueAnimatedExport(
        qint64 mediaId,
        qint64 startMs,
        qint64 endMs,
        const QString& format,
        int maxWidth = 960,
        int fps = 15,
        const QRect& cropRect = {},
        const QString& explicitOutputPath = {},
        double playbackSpeed = 1.0);

    // Joins clips in the given order into a new one.
    Q_INVOKABLE int enqueueMerge(const QVariantList& mediaIds);

    Q_INVOKABLE bool cancelJob(int jobId);
    Q_INVOKABLE bool cancelActiveJob();
    bool waitForIdle(int timeoutMs = 30000);
    QStringList buildArgumentsForCurrentPass(const Job& job) const;

signals:
    void stateChanged();
    void jobStarted(int jobId, const QString& title);
    void jobCompleted(int jobId, const QString& outputPath);
    void jobFailed(int jobId, const QString& errorMessage);
    void jobCancelled(int jobId);

private:
    int addJob(Job job);
    void startNextJob();
    void launchCurrentPass();
    void launchProcess(const QString& ffmpeg);
    void finishCancelledJob();
    void handleProcessReadyRead();
    void handleProcessFinished(int exitCode, int exitStatus);
    void finalizeCompletedJob(Job& job);
    static MergeSource readMergeSource(const QByteArray& listing, const QString& log);
    static void planMerge(Job& job);
    QStringList buildMergeArguments(const Job& job) const;
    void failCurrentJob(const QString& message);
    void applyLowPriorityToProcess();
    static void removePartialOutput(const Job& job);

    QString buildOutputPath(const QString& sourcePath, const QString& suffix, const QString& ext) const;
    QString buildVideoFilter(const Job& job, const TargetSizePlan* plan) const;

    Database* m_db = nullptr;
    LibraryModel* m_libraryModel = nullptr;
    Thumbnailer* m_thumbnailer = nullptr;
    ConfigManager* m_config = nullptr;

    QString m_hardwareEncoderName;
    QList<Job> m_jobs;
    int m_nextJobId = 1;
    int m_runningIndex = -1;
    QProcess* m_process = nullptr;
    // Looks into a clip before its job, which can take seconds on a slow disk.
    QThreadPool m_probePool;
    QString m_lastOutputPath;
    QString m_stderrTail;
    QByteArray m_stdoutBuffer;
    QByteArray m_probeOutput;
    QString m_probeLog;
    bool m_cancelRequested = false;
    bool m_shuttingDown = false;
};

}
