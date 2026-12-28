#include "capture/ICaptureBackend.h"
#include "core/AppCore.h"
#include "core/ConfigManager.h"
#include "core/HotkeyManager.h"
#include "core/NativeOsdOverlay.h"
#include "editor/ExportQueue.h"
#include "editor/MediaEditorController.h"
#include "editor/MpvItem.h"
#include "library/FileTrash.h"
#include "library/ClipMedia.h"
#include "library/Database.h"
#include "library/LibraryModel.h"
#include "library/HdrColors.h"
#include "library/Thumbnailer.h"

#include <algorithm>
#include <QRegularExpression>
#include <QApplication>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QVariant>
#include <QVariantMap>
#include <QtTest>

#include <clocale>
#include <memory>

using namespace fragman;

namespace {

class MockCaptureBackend final : public ICaptureBackend {
public:
    bool m_replayArmed = false;
    bool m_recording = false;

    bool initialize(const CaptureConfig&) override { return true; }
    void shutdown() override {}
    bool armReplay(int, int) override
    {
        m_replayArmed = true;
        return true;
    }
    void disarmReplay() override { m_replayArmed = false; }
    bool saveReplay() override { return true; }
    bool startRecording() override
    {
        m_recording = true;
        return true;
    }
    void stopRecording() override { m_recording = false; }
    bool isReplayArmed() const override { return m_replayArmed; }
    bool isRecording() const override { return m_recording; }
    std::vector<AudioSourceInfo> enumerateAudioSources() override
    {
        return {
            AudioSourceInfo{"game", "Oyun Sesi", false, false, true, true},
            AudioSourceInfo{"mic", "Mikrofon", true, false, false, true},
        };
    }
    ActiveWindowInfo getActiveWindow() override
    {
        return ActiveWindowInfo{
            "VALORANT  ",
            "VALORANT-Win64-Shipping.exe",
            "",
            1920,
            1080,
            false,
            false,
        };
    }
    EncoderCapabilities detectHardwareEncoders() override
    {
        EncoderCapabilities caps;
        caps.nvencH264 = true;
        caps.nvencHevc = true;
        caps.x264 = true;
        return caps;
    }
    bool isAvailable() const override { return true; }
};

bool createSyntheticTestMp4(const QString& outPath)
{
    const QString ffmpeg = Thumbnailer::resolveFfmpegExecutable();
    if (ffmpeg.isEmpty()) {
        return false;
    }

    QProcess proc;
    proc.start(
        ffmpeg,
        {
            QStringLiteral("-y"),
            QStringLiteral("-hide_banner"),
            QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"),
            QStringLiteral("-i"), QStringLiteral("testsrc2=size=640x360:rate=30:duration=3.2"),
            QStringLiteral("-f"), QStringLiteral("lavfi"),
            QStringLiteral("-i"), QStringLiteral("sine=frequency=440:sample_rate=48000:duration=3.2"),
            QStringLiteral("-c:v"), QStringLiteral("libx264"),
            QStringLiteral("-preset"), QStringLiteral("ultrafast"),
            QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
            QStringLiteral("-c:a"), QStringLiteral("aac"),
            QStringLiteral("-b:a"), QStringLiteral("96k"),
            outPath,
        });
    if (!proc.waitForFinished(25000)) {
        proc.kill();
        return false;
    }
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0 && QFileInfo::exists(outPath);
}

QImage makeArtwork(int width, int height, const QColor& c1, const QColor& c2)
{
    QImage img(width, height, QImage::Format_ARGB32);
    QPainter p(&img);
    QLinearGradient grad(0, 0, width, height);
    grad.setColorAt(0.0, c1);
    grad.setColorAt(1.0, c2);
    p.fillRect(0, 0, width, height, grad);
    p.end();
    return img;
}

}

class TestExport final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void testTargetSizeFormulaAndSmartDownscale();
    void testRealFfmpegLosslessTargetSizeAndAnimatedExports();
    void testFolderQuotaPrunerPreservesFavorites();
    void testAppCoreSettingsOsdAndPreviews();
    void testManualReplayStateSurvivesRestart();
    void testVaapiExportArgumentsAndLinuxAutostart();
    void testExportFallbackNamingAndPartialCleanup();
    void testTrackMixAndCropReachTheOutput();
    void testClipsAreMergedInOrder();
    void testHdrClip();
};

void TestExport::initTestCase()
{
    if (!qEnvironmentVariableIsSet("QSG_RHI_BACKEND")) {
        qputenv("QSG_RHI_BACKEND", "software");
    }
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    qApp->setQuitOnLastWindowClosed(false);
    std::setlocale(LC_NUMERIC, "C");
}

void TestExport::testTargetSizeFormulaAndSmartDownscale()
{
    const auto p1 = ExportQueue::computeTargetSizePlan(20.0, 30.0, 128);
    QCOMPARE(p1.videoBitrateKbps, 5005);
    QCOMPARE(p1.audioBitrateKbps, 128);
    QCOMPARE(p1.smartDownscaled, false);
    QCOMPARE(p1.targetHeight, 0);
    QCOMPARE(p1.targetFps, 0);

    const auto p2 = ExportQueue::computeTargetSizePlan(10.0, 40.0, 128);
    QCOMPARE(p2.videoBitrateKbps, 1797);
    QCOMPARE(p2.smartDownscaled, true);
    QCOMPARE(p2.targetHeight, 720);
    QCOMPARE(p2.targetFps, 60);

    const auto p3 = ExportQueue::computeTargetSizePlan(10.0, 80.0, 128);
    QCOMPARE(p3.videoBitrateKbps, 834);
    QCOMPARE(p3.smartDownscaled, true);
    QCOMPARE(p3.targetHeight, 720);
    QCOMPARE(p3.targetFps, 30);

    const auto p4 = ExportQueue::computeTargetSizePlan(1.0, 300.0, 128);
    QCOMPARE(p4.videoBitrateKbps, 250);
    QCOMPARE(p4.smartDownscaled, true);
    QCOMPARE(p4.targetHeight, 720);
    QCOMPARE(p4.targetFps, 30);

    // A 30 s part of a 60 s clip with 100 MB.
    const QVariantMap range = ExportQueue::sizeRange(100LL * 1024 * 1024, 60000, 30000, 30.0, false);
    QCOMPARE(range.value(QStringLiteral("sourceMb")).toDouble(), 50.0);
    QCOMPARE(range.value(QStringLiteral("mostMb")).toDouble(), 75.0);
    QCOMPARE(range.value(QStringLiteral("leastMb")).toDouble(), 2.0);
    QCOMPARE(ExportQueue::sizeRange(100LL * 1024 * 1024, 600000, 600000, 600.0, false).value(QStringLiteral("leastMb")).toDouble(), 27.0);
}

void TestExport::testRealFfmpegLosslessTargetSizeAndAnimatedExports()
{
    QVERIFY2(!Thumbnailer::resolveFfmpegExecutable().isEmpty(), "FFmpeg executable is required for Faz 4 export verification");

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString srcMp4 = tempDir.filePath(QStringLiteral("test_clip.mp4"));
    QVERIFY(createSyntheticTestMp4(srcMp4));

    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("export.db"))));
    ConfigManager cfg(tempDir.filePath(QStringLiteral("config.json")));
    QVERIFY(cfg.load());
    const QString capRoot = tempDir.filePath(QStringLiteral("Captures"));
    QDir().mkpath(capRoot);
    QVERIFY(cfg.setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), capRoot));
    Thumbnailer thumb(tempDir.filePath(QStringLiteral("thumbs")));
    LibraryModel model(&db);

    MediaItem src;
    src.filePath = srcMp4;
    src.fileName = QStringLiteral("test_clip.mp4");
    src.mediaType = QStringLiteral("clip");
    src.gameName = QStringLiteral("VALORANT");
    src.createdAtMs = 1700000000000LL;
    src.durationMs = 3200;
    src.width = 640;
    src.height = 360;
    src.fileSizeBytes = QFileInfo(srcMp4).size();
    const qint64 srcId = db.upsertMedia(src);
    QVERIFY(srcId > 0);
    model.reload();

    MediaEditorController editor(&db, &model, &thumb, &cfg);
    QVERIFY(editor.openMedia(srcId));
    QCOMPARE(editor.trimStartMs(), qint64(0));
    QCOMPARE(editor.trimEndMs(), qint64(3200));
    QVERIFY(!editor.hasTrimRange());
    editor.setTrimStartMs(500);
    editor.setTrimEndMs(2500);
    QVERIFY(editor.hasTrimRange());
    QCOMPARE(editor.trimmedDurationMs(), qint64(2000));
    editor.setTrimRangeMs(1000, 2200);
    QCOMPARE(editor.trimStartMs(), qint64(1000));
    QCOMPARE(editor.trimEndMs(), qint64(2200));
    QCOMPARE(editor.trimmedDurationMs(), qint64(1200));
    editor.setTrimRangeMs(2600, 3800);
    QCOMPARE(editor.trimStartMs(), qint64(2000));
    QCOMPARE(editor.trimEndMs(), qint64(3200));
    QCOMPARE(editor.trimmedDurationMs(), qint64(1200));
    editor.setTrimRangeMs(-400, 800);
    QCOMPARE(editor.trimStartMs(), qint64(0));
    QCOMPARE(editor.trimEndMs(), qint64(1200));
    QCOMPARE(editor.trimmedDurationMs(), qint64(1200));
    editor.resetTrim();
    QCOMPARE(editor.trimStartMs(), qint64(0));
    QCOMPARE(editor.trimEndMs(), qint64(3200));
    QVERIFY(!editor.hasTrimRange());

    ExportQueue queue(&db, &model, &thumb, &cfg);
    QSignalSpy completedSpy(&queue, &ExportQueue::jobCompleted);
    QSignalSpy failedSpy(&queue, &ExportQueue::jobFailed);

    const QString losslessOut = tempDir.filePath(QStringLiteral("out_lossless.mp4"));
    {
        // Cancelled before it ran, nothing may wait for it any longer.
        ClipMedia clips(&db, &queue, &model, tempDir.filePath(QStringLiteral("waves")));
        clips.copyRange(srcId, 0, 1000, 5);
        QVERIFY(clips.isCopying());
        QVERIFY(queue.cancelActiveJob());
        QTRY_VERIFY(!clips.isCopying());
        QTRY_VERIFY(!queue.isBusy());
        // One file cannot go while it is being read.
        QVERIFY(queue.enqueueLosslessTrim(srcId, 0, 1000) > 0);
        QVERIFY(!fragman::file_trash::erase(db.getById(srcId)->filePath));
        QVERIFY(queue.cancelActiveJob());
        QTRY_VERIFY(!queue.isBusy());
    }

    const int job1 = queue.enqueueLosslessTrim(srcId, 400, 2400, losslessOut);
    QVERIFY(job1 > 0);
    QVERIFY(queue.waitForIdle(30000));
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(completedSpy.count(), 1);
    QVERIFY(QFileInfo::exists(losslessOut));
    QVERIFY(QFileInfo(losslessOut).size() > 1000);

    const QString targetOut = tempDir.filePath(QStringLiteral("out_2pass.mp4"));
    const int job2 = queue.enqueueTargetSizeExport(
        srcId,
        0,
        3000,
        1.0,
        false,
        QRect(80, 40, 480, 270),
        targetOut);
    QVERIFY(job2 > 0);
    QVERIFY(queue.waitForIdle(30000));
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(completedSpy.count(), 2);
    QVERIFY(QFileInfo::exists(targetOut));
    const qint64 targetBytes = QFileInfo(targetOut).size();
    QVERIFY(targetBytes > 1000);
    QVERIFY2(targetBytes <= 1400000, qPrintable(QStringLiteral("Expected compressed MP4 <= 1.4 MB, got %1").arg(targetBytes)));

    const QString webpOut = tempDir.filePath(QStringLiteral("out_anim.webp"));
    const int job3 = queue.enqueueAnimatedExport(srcId, 500, 2000, QStringLiteral("webp"), 480, 12, {}, webpOut);
    QVERIFY(job3 > 0);
    QVERIFY(queue.waitForIdle(30000));
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(completedSpy.count(), 3);
    QVERIFY(QFileInfo::exists(webpOut));
    QVERIFY(QFileInfo(webpOut).size() > 500);

    const QString gifOut = tempDir.filePath(QStringLiteral("out_anim.gif"));
    const int job4 = queue.enqueueAnimatedExport(srcId, 500, 2000, QStringLiteral("gif"), 480, 12, {}, gifOut);
    QVERIFY(job4 > 0);
    QVERIFY(queue.waitForIdle(30000));
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(completedSpy.count(), 4);
    QVERIFY(QFileInfo::exists(gifOut));
    QVERIFY(QFileInfo(gifOut).size() > 500);

    const QString speedMutedOut = tempDir.filePath(QStringLiteral("out_2x_muted.mp4"));
    const int job5 = queue.enqueueLosslessTrim(srcId, 0, 2000, speedMutedOut, 2.0, 50.0, true, false);
    QVERIFY(job5 > 0);
    QVERIFY(queue.waitForIdle(30000));
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(completedSpy.count(), 5);
    QVERIFY(QFileInfo::exists(speedMutedOut));
    QVERIFY(QFileInfo(speedMutedOut).size() > 1000);
    const std::optional<MediaItem> speedItem = db.getByPath(speedMutedOut);
    QVERIFY(speedItem.has_value());
    QVERIFY(speedItem->durationMs <= 1250);
    {
        QProcess probe;
        probe.start(Thumbnailer::resolveFfmpegExecutable(), {QStringLiteral("-hide_banner"), QStringLiteral("-i"), speedMutedOut});
        probe.waitForFinished(5000);
        const QString info = QString::fromUtf8(probe.readAllStandardError());
        QVERIFY2(!info.contains(QStringLiteral("Audio:")),
                 qPrintable(QStringLiteral("Expected muted export to strip audio stream, got:\n%1").arg(info)));
        QVERIFY2(info.contains(QRegularExpression(QStringLiteral("Duration: 00:00:(01\\.|00\\.9)"))),
                 qPrintable(QStringLiteral("Expected ~1s duration at 2.0x speed, got:\n%1").arg(info)));
    }

    const QString halfVolOut = tempDir.filePath(QStringLiteral("out_50vol.mp4"));
    const int job6 = queue.enqueueLosslessTrim(srcId, 0, 2000, halfVolOut, 1.0, 50.0, false, false);
    QVERIFY(job6 > 0);
    QVERIFY(queue.waitForIdle(30000));
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(completedSpy.count(), 6);
    QVERIFY(QFileInfo::exists(halfVolOut));
    QVERIFY(QFileInfo(halfVolOut).size() > 1000);

    const int job7 = queue.enqueueLosslessTrim(srcId, 0, 1500);
    QVERIFY(job7 > 0);
    QVERIFY(queue.waitForIdle(30000));
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(completedSpy.count(), 7);
    const QString autoExportPath = completedSpy.at(6).at(1).toString();
    QVERIFY(QFileInfo::exists(autoExportPath));
    QCOMPARE(QFileInfo(autoExportPath).dir().dirName(), QStringLiteral("Exports"));

    const QString scanRoot = tempDir.filePath(QStringLiteral("ScanCheck"));
    const QString shotsDir = QDir(scanRoot).filePath(QStringLiteral("Screenshots"));
    const QString exportsDir = QDir(scanRoot).filePath(QStringLiteral("Exports"));
    QDir().mkpath(shotsDir);
    QDir().mkpath(exportsDir);
    const QString shotSample = QDir(shotsDir).filePath(QStringLiteral("VALORANT_2026-12-16_12-00-00.png"));
    QVERIFY(makeArtwork(320, 180, QColor("#112233"), QColor("#223344")).save(shotSample, "PNG"));
    const QString exportSample = QDir(exportsDir).filePath(QStringLiteral("CS2_2026-12-16_12-00-01.mp4"));
    QVERIFY(QFile::copy(srcMp4, exportSample));
    QCOMPARE(db.scanDirectory(scanRoot, true), 2);
    const std::optional<MediaItem> shotRow = db.getByPath(shotSample);
    QVERIFY(shotRow.has_value());
    QCOMPARE(shotRow->gameName, QStringLiteral("VALORANT"));
    const std::optional<MediaItem> exportRow = db.getByPath(exportSample);
    QVERIFY(exportRow.has_value());
    QCOMPARE(exportRow->gameName, QStringLiteral("Counter-Strike 2"));

    QCOMPARE(db.totalCount(), 10);
    thumb.waitForDone();
}

void TestExport::testFolderQuotaPrunerPreservesFavorites()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString capDir = tempDir.filePath(QStringLiteral("Captures"));
    QDir().mkpath(capDir);

    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_TestExport_Quota_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("app.log"));
    opts.databasePath = tempDir.filePath(QStringLiteral("quota.db"));
    opts.thumbnailCacheDir = tempDir.filePath(QStringLiteral("thumbs"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    opts.watchdogIntervalMs = 200;
    opts.customBackend = std::make_shared<MockCaptureBackend>();

    AppCore core(opts);
    QVERIFY(core.acquireSingleInstanceLock());
    QVERIFY(core.initialize());
    core.setQuotaEnabled(true);
    core.configManager()->setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), capDir);

    auto writeSizedFile = [&](const QString& name, qint64 bytes, qint64 createdMs, bool fav) {
        const QString fullPath = QDir(capDir).filePath(name);
        QFile f(fullPath);
        if (!f.open(QIODevice::WriteOnly)) {
            return QString();
        }
        f.write(QByteArray(static_cast<int>(bytes), 'A'));
        f.close();

        MediaItem item;
        item.filePath = fullPath;
        item.fileName = name;
        item.mediaType = QStringLiteral("clip");
        item.gameName = QStringLiteral("VALORANT");
        item.createdAtMs = createdMs;
        item.durationMs = 5000;
        item.fileSizeBytes = bytes;
        item.favorite = fav;
        const qint64 id = core.database()->upsertMedia(item);
        if (id <= 0) {
            return QString();
        }
        return fullPath;
    };

    const QString oldestFav = writeSizedFile(QStringLiteral("A_2026-01-01_10-00-00.mp4"), 20480, 1000, true);
    const QString olderNormal = writeSizedFile(QStringLiteral("B_2026-01-01_10-00-01.mp4"), 20480, 2000, false);
    const QString newestNormal = writeSizedFile(QStringLiteral("C_2026-01-01_10-00-02.mp4"), 20480, 3000, false);
    QVERIFY(!oldestFav.isEmpty());
    QVERIFY(!olderNormal.isEmpty());
    QVERIFY(!newestNormal.isEmpty());
    core.libraryModel()->reload();
    QCOMPARE(core.database()->totalCount(), 3);

    core.setQuotaMaxGb(0);
    QCOMPARE(core.configManager()->quotaMaxGb(), 0);
    QCOMPARE(core.enforceStorageQuota(), 0);
    QCOMPARE(core.database()->totalCount(), 3);

    core.setQuotaMaxGb(150);
    QCOMPARE(core.configManager()->quotaMaxGb(), 100);

    const int deletedCount = core.enforceStorageQuotaBytes(45000);
    QCOMPARE(deletedCount, 1);
    QVERIFY(QFileInfo::exists(oldestFav));
    QVERIFY(!QFileInfo::exists(olderNormal));
    QVERIFY(QFileInfo::exists(newestNormal));
    QCOMPARE(core.database()->totalCount(), 2);

    // What is in the trash goes first.
    const QString deleted = writeSizedFile(QStringLiteral("D_2026-01-01_10-00-03.mp4"), 20480, 600, false);
    const auto trashedItem = core.database()->getByPath(deleted);
    QVERIFY(trashedItem && core.libraryModel()->deleteItem(trashedItem->id, true));
    QCOMPARE(core.database()->trashedMedia().size(), 1);
    QCOMPARE(core.enforceStorageQuotaBytes(45000), 0);
    QVERIFY(core.database()->trashedMedia().isEmpty());
    QVERIFY(QFileInfo::exists(newestNormal));

    // Old trash goes even without a limit.
    const QString old = writeSizedFile(QStringLiteral("E_2026-01-01_10-00-04.mp4"), 100, 600, false);
    const qint64 oldId = core.database()->getByPath(old)->id;
    QVERIFY(core.libraryModel()->deleteItem(oldId, true));
    QCOMPARE(core.eraseOldTrash(), 0);
    QVERIFY(core.database()->setTrashed(oldId, core.database()->getById(oldId)->filePath, 1));
    QCOMPARE(core.eraseOldTrash(), 1);
    QCOMPARE(core.database()->totalCount(), 2);

    const QString unplugged = writeSizedFile(QStringLiteral("F_2026-01-01_10-00-05.mp4"), 20480, 500, false);
    QVERIFY(QFile::rename(unplugged, unplugged + QStringLiteral(".away")));
    QCOMPARE(core.enforceStorageQuotaBytes(45000), 0);
    QVERIFY(QFileInfo::exists(newestNormal));
    QCOMPARE(core.database()->totalCount(), 3);

    // Files that are not from Fragman neither count nor go, wherever they are.
    const QString holiday = writeSizedFile(QStringLiteral("holiday.mp4"), 90000, 100, false);
    const QString outside = writeSizedFile(QStringLiteral("../G_2026-01-01_10-00-06.mp4"), 90000, 100, false);
    QCOMPARE(core.enforceStorageQuotaBytes(45000), 0);
    QVERIFY(QFileInfo::exists(holiday) && QFileInfo::exists(outside));

    // A held file stays until it is let go.
    fragman::file_trash::hold(newestNormal);
    QCOMPARE(core.enforceStorageQuotaBytes(25000), 0);
    QVERIFY(QFileInfo::exists(newestNormal));
    fragman::file_trash::release(newestNormal);
    QCOMPARE(core.enforceStorageQuotaBytes(25000), 1);
    QVERIFY(!QFileInfo::exists(newestNormal) && QFileInfo::exists(oldestFav));

    // The same for what other programs keep in a folder called .trash.
    QVERIFY(QDir(capDir).mkpath(QStringLiteral(".trash")));
    const QString foreign = writeSizedFile(QStringLiteral(".trash/family.mp4"), 90000, 100, false);
    QVERIFY(core.database()->setTrashed(core.database()->getByPath(foreign)->id, foreign, 1));
    QCOMPARE(core.eraseOldTrash(), 0);
    QCOMPARE(core.enforceStorageQuotaBytes(25000), 0);
    QVERIFY(QFileInfo::exists(foreign));
}

void TestExport::testManualReplayStateSurvivesRestart()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    auto makeOpts = [&](const QString& tag) {
        AppCore::Options opts;
        opts.instanceKey = QStringLiteral("Fragman_TestExport_Restore%1_%2")
                               .arg(tag, QUuid::createUuid().toString(QUuid::Id128));
        opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
        opts.logFilePath = tempDir.filePath(QStringLiteral("app.log"));
        opts.databasePath = tempDir.filePath(QStringLiteral("restore.db"));
        opts.thumbnailCacheDir = tempDir.filePath(QStringLiteral("thumbs"));
        opts.enableTray = false;
        opts.enableNativeHotkeys = false;
        opts.enableNativeSystemIntegration = false;
        opts.scanLibraryOnStartup = false;
        opts.watchdogIntervalMs = 200;
        opts.customBackend = std::make_shared<MockCaptureBackend>();
        return opts;
    };

    {
        AppCore core(makeOpts(QStringLiteral("A")));
        QVERIFY(core.acquireSingleInstanceLock());
        QVERIFY(core.initialize());
        core.setReplayMode(QStringLiteral("manual"));
        QVERIFY(!core.replayArmed());
        QVERIFY(core.toggleReplayArm());
        QVERIFY(core.replayArmed());
    }
    {
        AppCore core(makeOpts(QStringLiteral("B")));
        QVERIFY(core.acquireSingleInstanceLock());
        QVERIFY(core.initialize());
        QCOMPARE(core.configManager()->replayMode(), QStringLiteral("manual"));
        QVERIFY(core.replayArmed());
        QVERIFY(core.toggleReplayArm());
        QVERIFY(!core.replayArmed());
    }
    {
        AppCore core(makeOpts(QStringLiteral("C")));
        QVERIFY(core.acquireSingleInstanceLock());
        QVERIFY(core.initialize());
        QVERIFY(!core.replayArmed());
    }
}

void TestExport::testAppCoreSettingsOsdAndPreviews()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString capRoot = tempDir.filePath(QStringLiteral("Captures"));
    QDir().mkpath(capRoot);
    const QString valDir = QDir(capRoot).filePath(QStringLiteral("VALORANT"));
    QDir().mkpath(valDir);
    const QString realClipPath = QDir(valDir).filePath(QStringLiteral("VAL_ascent_clutch.mp4"));
    QVERIFY(createSyntheticTestMp4(realClipPath));

    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_TestExport_UI_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("app.log"));
    opts.databasePath = tempDir.filePath(QStringLiteral("ui.db"));
    opts.thumbnailCacheDir = tempDir.filePath(QStringLiteral("thumbs"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    opts.watchdogIntervalMs = 200;
    opts.customBackend = std::make_shared<MockCaptureBackend>();

    AppCore core(opts);
    QVERIFY(core.acquireSingleInstanceLock());
    QVERIFY(core.initialize());

    core.configManager()->setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), capRoot);
    core.setReplayMode(QStringLiteral("auto_game"));
    core.setCaptureFps(120);
    core.setHdrEnabled(true);
    core.setQuotaEnabled(true);
    core.setQuotaMaxGb(50);
    core.setOsdEnabled(true);
    core.setOsdPosition(QStringLiteral("top_left"));
    QCOMPARE(core.configManager()->osdPosition(), QStringLiteral("top_left"));
    core.setOsdPosition(QStringLiteral("bottom_left"));
    QCOMPARE(core.configManager()->osdPosition(), QStringLiteral("bottom_left"));
    core.setOsdPosition(QStringLiteral("bottom_right"));
    core.setOsdDurationMs(2200);
    QCOMPARE(core.configManager()->osdSound(), QStringLiteral("off"));
    core.setOsdSound(QStringLiteral("tap"));
    QCOMPARE(core.configManager()->osdSound(), QStringLiteral("tap"));
    core.setOsdSoundPath(QString());
    QCOMPARE(core.configManager()->osdSound(), QStringLiteral("off"));
    core.setOsdSoundPath(QStringLiteral("/tmp/notify_chime.wav"));
    QCOMPARE(core.configManager()->osdSound(), QStringLiteral("file"));
    core.setOsdOpacityPct(20);
    QCOMPARE(core.configManager()->osdOpacityPct(), 40);
    core.setOsdOpacityPct(140);
    QCOMPARE(core.configManager()->osdOpacityPct(), 100);
    core.setOsdOpacityPct(75);
    QCOMPARE(core.configManager()->osdOpacityPct(), 75);
    core.setOsdSize(QStringLiteral("small"));
    QCOMPARE(core.configManager()->osdSize(), QStringLiteral("small"));
    core.setOsdSize(QStringLiteral("invalid_preset"));
    QCOMPARE(core.configManager()->osdSize(), QStringLiteral("normal"));
    core.setOsdSize(QStringLiteral("large"));
    QCOMPARE(core.configManager()->osdSize(), QStringLiteral("large"));
    core.setOsdSize(QStringLiteral("normal"));

    QCOMPARE(core.osdProgressStyle(), QStringLiteral("ring"));
    core.setOsdProgressStyle(QStringLiteral("bar"));
    QCOMPARE(core.osdProgressStyle(), QStringLiteral("bar"));
    {
        ConfigManager reloadedBar(opts.configFilePath);
        QVERIFY(reloadedBar.load());
        QCOMPARE(reloadedBar.osdProgressStyle(), QStringLiteral("bar"));
    }
    core.setOsdProgressStyle(QStringLiteral("unknown"));
    QCOMPARE(core.osdProgressStyle(), QStringLiteral("ring"));

    QCOMPARE(core.configManager()->osdOnScreenshot(), true);
    core.setOsdOnScreenshot(false);
    QCOMPARE(core.configManager()->osdOnScreenshot(), false);
    core.setOsdOnScreenshot(true);

    QCOMPARE(core.osdGlassEffect(), false);
    QCOMPARE(core.configManager()->osdGlassEffect(), false);
    core.setOsdGlassEffect(true);
    QCOMPARE(core.osdGlassEffect(), true);
    QCOMPARE(core.configManager()->osdGlassEffect(), true);
    {
        ConfigManager reloadedGlass(opts.configFilePath);
        QVERIFY(reloadedGlass.load());
        QCOMPARE(reloadedGlass.osdGlassEffect(), true);
    }
    core.setOsdGlassEffect(false);
    QCOMPARE(core.osdGlassEffect(), false);

    core.setFilenameTemplate(QStringLiteral("{game}_{date}_{time}_pro"));
    core.setFontFamily(QStringLiteral("Consolas"));
    QCOMPARE(core.configManager()->confirmBeforeDelete(), true);
    core.setConfirmBeforeDelete(false);
    QCOMPARE(core.configManager()->confirmBeforeDelete(), false);
    core.setConfirmBeforeDelete(true);
    QCOMPARE(core.configManager()->confirmBeforeDelete(), true);

    QVERIFY(core.setRunAsAdmin(true));
    core.setStartWithSystem(true);

    QCOMPARE(core.configManager()->replayMode(), QStringLiteral("auto_game"));
    QCOMPARE(core.configManager()->captureFps(), 120);
    QCOMPARE(core.configManager()->hdrEnabled(), true);
    QCOMPARE(core.configManager()->quotaEnabled(), true);
    QCOMPARE(core.configManager()->quotaMaxGb(), 50);
    QCOMPARE(core.configManager()->osdEnabled(), true);
    QCOMPARE(core.configManager()->osdPosition(), QStringLiteral("bottom_right"));
    QCOMPARE(core.configManager()->osdDurationMs(), 2200);
    QCOMPARE(core.configManager()->osdSoundPath(), QStringLiteral("/tmp/notify_chime.wav"));
    QCOMPARE(core.configManager()->osdOpacityPct(), 75);
    QCOMPARE(core.configManager()->osdSize(), QStringLiteral("normal"));
    QCOMPARE(core.configManager()->filenameTemplate(), QStringLiteral("{game}_{date}_{time}_pro"));
    QCOMPARE(core.configManager()->fontFamily(), QStringLiteral("Consolas"));
    QCOMPARE(core.configManager()->runAsAdmin(), true);
    QCOMPARE(core.configManager()->startWithSystem(), true);

    QVERIFY(NativeOsdOverlay::scaleForPreset(QStringLiteral("small")) < NativeOsdOverlay::scaleForPreset(QStringLiteral("normal")));
    QVERIFY(NativeOsdOverlay::scaleForPreset(QStringLiteral("normal")) < NativeOsdOverlay::scaleForPreset(QStringLiteral("large")));

    NativeOsdOverlay::ToastSpec specSmall;
    specSmall.title = QStringLiteral("Anlık Tekrar açık");
    specSmall.detail = QStringLiteral("Son 60 sn · NVENC HEVC");
    specSmall.kind = QStringLiteral("replay");
    specSmall.sizePreset = QStringLiteral("small");

    NativeOsdOverlay::ToastSpec specNormal = specSmall;
    specNormal.sizePreset = QStringLiteral("normal");
    specNormal.opacityPercent = 100;

    NativeOsdOverlay::ToastSpec specLarge = specNormal;
    specLarge.sizePreset = QStringLiteral("large");

    QSize szSmall, szNormal, szLarge;
    const QImage imgSmall = NativeOsdOverlay::renderCardImage(specSmall, 0.75, 1.0, &szSmall);
    const QImage imgNormal100 = NativeOsdOverlay::renderCardImage(specNormal, 0.75, 1.0, &szNormal);
    const QImage imgLarge = NativeOsdOverlay::renderCardImage(specLarge, 0.75, 1.0, &szLarge);

    QCOMPARE(imgNormal100.format(), QImage::Format_ARGB32_Premultiplied);
    QVERIFY(!imgSmall.isNull() && !imgNormal100.isNull() && !imgLarge.isNull());
    QVERIFY(szSmall.width() < szNormal.width() && szNormal.width() < szLarge.width());
    QVERIFY(szSmall.height() < szNormal.height() && szNormal.height() < szLarge.height());

    NativeOsdOverlay::ToastSpec specOp50 = specNormal;
    specOp50.opacityPercent = 50;
    const QImage imgNormal50 = NativeOsdOverlay::renderCardImage(specOp50, 0.75, 1.0);
    const int sampleX = imgNormal100.width() - 34;
    const int sampleY = imgNormal100.height() / 2;
    const int alpha100 = qAlpha(imgNormal100.pixel(sampleX, sampleY));
    const int alpha50 = qAlpha(imgNormal50.pixel(sampleX, sampleY));
    QVERIFY2(alpha50 > 0 && alpha50 < alpha100,
             qPrintable(QStringLiteral("Expected alpha50 (%1) < alpha100 (%2)").arg(alpha50).arg(alpha100)));

    const QImage imgHiDpi = NativeOsdOverlay::renderCardImage(specNormal, 0.75, 1.5);
    QVERIFY(imgHiDpi.width() > imgNormal100.width() && imgHiDpi.height() > imgNormal100.height());

    for (const QString& kind : {QStringLiteral("replay"), QStringLiteral("replay_off"), QStringLiteral("clip"), QStringLiteral("screenshot"), QStringLiteral("record"), QStringLiteral("bookmark")}) {
        NativeOsdOverlay::ToastSpec ks = specNormal;
        ks.kind = kind;
        const QImage kImg = NativeOsdOverlay::renderCardImage(ks, 0.8, 1.0);
        QVERIFY(!kImg.isNull());
        QVERIFY(qAlpha(kImg.pixel(sampleX, sampleY)) > 0);
    }

    {
        NativeOsdOverlay::ToastSpec ringSpec = specNormal;
        ringSpec.progressStyle = QStringLiteral("ring");
        NativeOsdOverlay::ToastSpec barSpec = specNormal;
        barSpec.progressStyle = QStringLiteral("bar");
        QSize szRing, szBar;
        const QImage ringImg = NativeOsdOverlay::renderCardImage(ringSpec, 0.65, 1.0, &szRing);
        const QImage barImg = NativeOsdOverlay::renderCardImage(barSpec, 0.65, 1.0, &szBar);
        QVERIFY(!ringImg.isNull() && !barImg.isNull());
        QCOMPARE(szRing, szBar);
        QVERIFY(ringImg != barImg);
        QVERIFY(qAlpha(ringImg.pixel(ringImg.width() / 2, ringImg.height() / 2)) > 0);
    }

    QImage brightBackdrop(320, 64, QImage::Format_RGB32);
    for (int y = 0; y < brightBackdrop.height(); ++y) {
        for (int x = 0; x < brightBackdrop.width(); ++x) {
            brightBackdrop.setPixel(x, y, qRgb(215, 225 - (x % 40), 240));
        }
    }
    for (const QString& ps : {QStringLiteral("ring"), QStringLiteral("bar")}) {
        NativeOsdOverlay::ToastSpec solidSpec = specNormal;
        solidSpec.progressStyle = ps;
        solidSpec.glassEffect = false;
        const QImage solidImg = NativeOsdOverlay::renderCardImage(solidSpec, 0.65, 1.0);

        NativeOsdOverlay::ToastSpec glassNoBg = solidSpec;
        glassNoBg.glassEffect = true;
        const QImage glassFallbackImg = NativeOsdOverlay::renderCardImage(glassNoBg, 0.65, 1.0);
        QVERIFY(!glassFallbackImg.isNull());
        QCOMPARE(glassFallbackImg.size(), solidImg.size());
        QCOMPARE(glassFallbackImg.format(), QImage::Format_ARGB32_Premultiplied);

        const QImage glassWithBg = NativeOsdOverlay::renderCardImage(glassNoBg, 0.65, 1.0, nullptr, brightBackdrop);
        QVERIFY(!glassWithBg.isNull());
        QCOMPARE(glassWithBg.size(), solidImg.size());
        QVERIFY(glassWithBg != solidImg);

        const QImage blurOnly = NativeOsdOverlay::renderCardImage(solidSpec, 0.65, 1.0, nullptr, brightBackdrop);
        QCOMPARE(blurOnly.size(), solidImg.size());
        QVERIFY(blurOnly != solidImg);
        QVERIFY(blurOnly != glassWithBg);
        QVERIFY(glassFallbackImg != solidImg);
    }

    QCOMPARE(core.configManager()->osdBlur(), QStringLiteral("off"));
    core.setOsdBlur(QStringLiteral("strong"));
    QCOMPARE(core.configManager()->osdBlur(), QStringLiteral("strong"));
    QCOMPARE(core.configManager()->osdGlassEffect(), false);
    core.setOsdBlur(QStringLiteral("bogus"));
    QCOMPARE(core.configManager()->osdBlur(), QStringLiteral("off"));

    {
        const QRect cardInRaw(20, 20, 280, 24);
        QVERIFY(NativeOsdOverlay::processBackdrop(brightBackdrop, cardInRaw, QStringLiteral("off"), 1.0).isNull());
        const QImage lightBd = NativeOsdOverlay::processBackdrop(brightBackdrop, cardInRaw, QStringLiteral("light"), 1.0);
        const QImage strongBd = NativeOsdOverlay::processBackdrop(brightBackdrop, cardInRaw, QStringLiteral("strong"), 1.0);
        QVERIFY(!lightBd.isNull() && !strongBd.isNull());
        QVERIFY(lightBd.width() > strongBd.width());
        QVERIFY(qAbs(lightBd.width() - cardInRaw.width() / 2) <= 1);
    }

    if (qEnvironmentVariableIsSet("FRAGMAN_OSD_PREVIEW_DIR")) {
        const QString osdDir = qEnvironmentVariable("FRAGMAN_OSD_PREVIEW_DIR");
        QDir().mkpath(osdDir);
        auto saveOsdSample = [&](const QString& name, const QString& kind, const QString& title, const QString& detail) {
            NativeOsdOverlay::ToastSpec s;
            s.kind = kind;
            s.title = title;
            s.detail = detail;
            s.opacityPercent = 92;
            const QImage rendered = NativeOsdOverlay::renderCardImage(s, 0.72, 2.0);
            QVERIFY(rendered.save(osdDir + QStringLiteral("/") + name));
        };
        saveOsdSample(QStringLiteral("osd_replay.png"), QStringLiteral("replay"), QStringLiteral("Anlık Tekrar açık"), QStringLiteral(""));
        saveOsdSample(QStringLiteral("osd_clip.png"), QStringLiteral("clip"), QStringLiteral("Klip kaydedildi"), QStringLiteral("Son 60 sn · Rust.mp4"));
        saveOsdSample(QStringLiteral("osd_screenshot.png"), QStringLiteral("screenshot"), QStringLiteral("Ekran görüntüsü kaydedildi"), QStringLiteral("2560×1440 · Rust.png"));
        saveOsdSample(QStringLiteral("osd_record.png"), QStringLiteral("record"), QStringLiteral("Kayıt başladı"), QStringLiteral("NVENC H.264 · 60 FPS"));

        QImage scene(900, 200, QImage::Format_RGB32);
        {
            QPainter sp(&scene);
            QLinearGradient g(0, 0, scene.width(), scene.height());
            g.setColorAt(0.0, QColor(255, 94, 58));
            g.setColorAt(0.35, QColor(255, 196, 0));
            g.setColorAt(0.65, QColor(0, 180, 216));
            g.setColorAt(1.0, QColor(110, 40, 220));
            sp.fillRect(scene.rect(), g);
            sp.setPen(QPen(QColor(255, 255, 255), 6));
            for (int x = 0; x < scene.width(); x += 46) {
                sp.drawLine(x, 0, x + 120, scene.height());
            }
        }
        scene.save(osdDir + QStringLiteral("/osd_scene.png"));
        struct Mode { QString name; bool glass; QString blur; };
        const QList<Mode> modes{
            {QStringLiteral("solid"), false, QStringLiteral("off")},
            {QStringLiteral("blur"), false, QStringLiteral("strong")},
            {QStringLiteral("glass"), true, QStringLiteral("off")},
            {QStringLiteral("frosted"), true, QStringLiteral("strong")},
        };
        for (const QString& st : {QStringLiteral("ring"), QStringLiteral("bar")}) {
            for (const Mode& m : modes) {
                NativeOsdOverlay::ToastSpec gs;
                gs.progressStyle = st;
                gs.kind = QStringLiteral("clip");
                gs.title = QStringLiteral("Klip kaydedildi");
                gs.detail = QStringLiteral("Son 60 sn · Valorant.mp4");
                gs.opacityPercent = 100;
                gs.glassEffect = m.glass;
                const qreal dprG = 2.0;
                QSize cardSz;
                NativeOsdOverlay::renderCardImage(gs, 0.0, dprG, &cardSz);
                const int padPx = qRound(10.0 * dprG);
                const QRect cardPx(120, 50, qRound(cardSz.width() * dprG), qRound(cardSz.height() * dprG));
                const QImage sceneHi = scene.scaled(scene.size() * dprG);
                const QImage bd = NativeOsdOverlay::processBackdrop(sceneHi, cardPx, m.blur, dprG);
                const QImage card = NativeOsdOverlay::renderCardImage(gs, 0.62, dprG, nullptr, bd);
                QImage comp = sceneHi.copy(cardPx.adjusted(-padPx - 40, -padPx - 30, padPx + 40, padPx + 30))
                                  .convertToFormat(QImage::Format_ARGB32_Premultiplied);
                QPainter cp(&comp);
                cp.drawImage(40, 30, card);
                cp.end();
                QVERIFY(comp.save(osdDir + QStringLiteral("/gallery_%1_%2.png").arg(st, m.name)));
            }
        }
    }

    QVERIFY(core.toggleReplayArm());
    QVERIFY(core.isOsdVisible());
    QCOMPARE(core.osdKind(), QStringLiteral("replay"));
    QVERIFY(core.osdDetail().isEmpty());
    QVERIFY(core.saveReplayClip());
    QCOMPARE(core.osdKind(), QStringLiteral("clip"));
    QVERIFY2(core.osdDetail().contains(QStringLiteral("Captures")),
             qPrintable(QStringLiteral("Expected save location in OSD detail, got: %1").arg(core.osdDetail())));
    QVERIFY(core.toggleReplayArm());
    QCOMPARE(core.osdKind(), QStringLiteral("replay_off"));
    QVERIFY(core.osdDetail().isEmpty());
    core.dismissOsdNotification();
    QVERIFY(!core.isOsdVisible());

    MediaItem clip;
    clip.filePath = realClipPath;
    clip.fileName = QStringLiteral("VAL_ascent_clutch.mp4");
    clip.mediaType = QStringLiteral("clip");
    clip.gameName = QStringLiteral("VALORANT");
    clip.createdAtMs = QDateTime::currentMSecsSinceEpoch();
    clip.durationMs = 3200;
    clip.width = 640;
    clip.height = 360;
    clip.fileSizeBytes = QFileInfo(realClipPath).size();
    const qint64 clipId = core.database()->upsertMedia(clip);
    QVERIFY(clipId > 0);
    QVERIFY(makeArtwork(320, 180, QColor("#1e5b38"), QColor("#0d1512"))
                .save(core.thumbnailer()->thumbnailPathFor(clipId), "WEBP"));

    const QString shotPath = QDir(capRoot).filePath(QStringLiteral("elden_boss.png"));
    QVERIFY(makeArtwork(1280, 720, QColor("#352814"), QColor("#100d09")).save(shotPath, "PNG"));
    MediaItem shotItem;
    shotItem.filePath = shotPath;
    shotItem.fileName = QStringLiteral("elden_boss.png");
    shotItem.mediaType = QStringLiteral("screenshot");
    shotItem.gameName = QStringLiteral("Elden Ring");
    shotItem.createdAtMs = clip.createdAtMs - 60000;
    shotItem.width = 1280;
    shotItem.height = 720;
    shotItem.favorite = true;
    shotItem.fileSizeBytes = QFileInfo(shotPath).size();
    const qint64 shotId = core.database()->upsertMedia(shotItem);
    QVERIFY(shotId > 0);
    QVERIFY(makeArtwork(320, 180, QColor("#45351a"), QColor("#141008"))
                .save(core.thumbnailer()->thumbnailPathFor(shotId), "WEBP"));

    core.libraryModel()->reload();

    QCOMPARE(core.configManager()->exportUseGpuFast(), false);
    core.setExportUseGpuFast(true);
    QCOMPARE(core.configManager()->exportUseGpuFast(), true);
    core.setExportUseGpuFast(false);
    QCOMPARE(core.configManager()->exportUseGpuFast(), false);

    core.finishIntro();
    core.openWindow();
    QVERIFY(core.isWindowOpen());
    QCoreApplication::processEvents();
    QTest::qWait(150);

    core.mainWindow()->setProperty("activeTab", 1);
    QCoreApplication::processEvents();
    core.mainWindow()->setProperty("activeTab", 2);
    QCoreApplication::processEvents();
    QCOMPARE(core.mainWindow()->property("activeTab").toInt(), 2);
    {
        QMouseEvent backEvt(QEvent::MouseButtonPress, QPointF(20, 20), QPointF(20, 20), Qt::BackButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(core.mainWindow(), &backEvt);
        QCoreApplication::processEvents();
        QCOMPARE(core.mainWindow()->property("activeTab").toInt(), 1);

        QMouseEvent fwdEvt(QEvent::MouseButtonPress, QPointF(20, 20), QPointF(20, 20), Qt::ForwardButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(core.mainWindow(), &fwdEvt);
        QCoreApplication::processEvents();
        QCOMPARE(core.mainWindow()->property("activeTab").toInt(), 2);

        core.mainWindow()->setProperty("activeTab", 4);
        QCoreApplication::processEvents();
    }

    {
        QQuickWindow* window = core.mainWindow();
        const auto find = [window](const QString& name) -> QQuickItem* {
            QList<QQuickItem*> open{window->contentItem()};
            while (!open.isEmpty()) {
                QQuickItem* item = open.takeLast();
                if (item->objectName() == name && item->isVisible()) {
                    return item;
                }
                open += item->childItems();
            }
            return nullptr;
        };
        const auto click = [window](QQuickItem* item, QPointF offset = {}) {
            const QPointF at = offset.isNull() ? item->boundingRect().center() : offset;
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, item->mapToScene(at).toPoint());
        };
        MediaEditorController* editor = core.editorController();

        const QString extraPath = QDir(capRoot).filePath(QStringLiteral("elden_run.mp4"));
        QVERIFY(QFile::copy(realClipPath, extraPath));
        MediaItem extra = clip;
        extra.filePath = extraPath;
        extra.fileName = QStringLiteral("elden_run.mp4");
        extra.gameName = QStringLiteral("Elden Ring");
        extra.createdAtMs = clip.createdAtMs - 120000;
        const qint64 extraId = core.database()->upsertMedia(extra);
        QVERIFY(extraId > 0);
        core.libraryModel()->reload();
        window->resize(1400, 860);
        QTest::qWait(300);

        // Home: the latest session, its clips and the pages behind it.
        QCOMPARE(window->property("activeTab").toInt(), 4);
        QVERIFY(find(QStringLiteral("homeStatus")));
        QVERIFY(find(QStringLiteral("homeHero")));
        for (const bool newest : {true, false}) {
            const QString gonePath = QDir(capRoot).filePath(QStringLiteral("gone_%1.mp4").arg(newest));
            QVERIFY(QFile::copy(realClipPath, gonePath));
            MediaItem gone = clip;
            gone.filePath = gonePath;
            gone.fileName = QFileInfo(gonePath).fileName();
            gone.createdAtMs = clip.createdAtMs + (newest ? 60000 : -180000);
            const qint64 goneId = core.database()->upsertMedia(gone);
            core.libraryModel()->reload();
            const QString button = newest ? QStringLiteral("homeDeleteButton") : QStringLiteral("homeRowDeleteButton");
            QTRY_VERIFY(find(button));
            QTest::qWait(100);
            click(find(button));
            QTRY_VERIFY(find(QStringLiteral("confirmButton")));
            QTest::qWait(250);
            click(find(QStringLiteral("confirmButton")));
            QTRY_VERIFY(core.database()->getById(goneId)->deletedAtMs > 0);
            QVERIFY(core.libraryModel()->eraseItem(goneId));
            QTRY_VERIFY(!find(QStringLiteral("confirmButton")));
        }

        // Settings: every key and every group of keys goes back to what it was.
        const int bookmark = static_cast<int>(HotkeyManager::HotkeyAction::AddBookmark);
        const auto bookmarkKeys = [&]() { return core.hotkeyManager()->bindingSequence(HotkeyManager::HotkeyAction::AddBookmark); };
        window->setProperty("activeTab", 2);
        QTRY_VERIFY(find(QStringLiteral("settingsCategory_keys")));
        click(find(QStringLiteral("settingsCategory_keys")));
        QTRY_VERIFY(find(QStringLiteral("hotkeyReset_addBookmark")));
        QVERIFY(!find(QStringLiteral("hotkeyReset_addBookmark"))->isEnabled());
        QVERIFY(!find(QStringLiteral("groupReset")));
        for (const QString& button : {QStringLiteral("hotkeyReset_addBookmark"), QStringLiteral("groupReset")}) {
            QVERIFY(core.updateHotkey(bookmark, QStringLiteral("Alt+N")));
            QTRY_VERIFY(find(button) && find(button)->isEnabled());
            QTest::qWait(100);
            click(find(button));
            QTRY_COMPARE(bookmarkKeys(), QStringLiteral("Alt+B"));
            QTRY_VERIFY(!find(QStringLiteral("groupReset")));
        }
        window->setProperty("activeTab", 4);
        QTRY_VERIFY(find(QStringLiteral("homeHero")));
        QTest::qWait(200);
        click(find(QStringLiteral("homeHero")), {20, 20});
        QTRY_VERIFY(find(QStringLiteral("focusPicture")));
        QCOMPARE(editor->mediaId(), clipId);
        QVERIFY(!editor->hasTrimRange());
        QTRY_VERIFY(window->findChild<MpvItem*>());
        QQuickItem* volume = find(QStringLiteral("focusVolume"));
        QVERIFY(volume);
        click(volume, {volume->width() / 2, volume->height() / 2});
        QTRY_VERIFY(std::abs(window->findChild<MpvItem*>()->property("volume").toReal() - 50) < 8);
        click(find(QStringLiteral("focusNext")));
        QTRY_COMPARE(editor->mediaId(), extraId);
        QVERIFY(std::abs(window->findChild<MpvItem*>()->property("volume").toReal() - 50) < 8);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!find(QStringLiteral("focusPicture")));
        QCOMPARE(window->property("activeTab").toInt(), 4);
        click(find(QStringLiteral("homeTrimButton")));
        QTRY_VERIFY(find(QStringLiteral("focusPicture")));
        QCOMPARE(editor->mediaId(), clipId);
        QTRY_VERIFY(editor->hasTrimRange());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!find(QStringLiteral("focusPicture")));
        QVERIFY(find(QStringLiteral("homeShot_0")));
        click(find(QStringLiteral("homeShot_0")));
        QTRY_VERIFY(find(QStringLiteral("focusPicture")));
        QCOMPARE(editor->mediaId(), shotId);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!find(QStringLiteral("focusPicture")));
        click(find(QStringLiteral("clipsTabButton")));
        QCOMPARE(window->property("activeTab").toInt(), 0);
        QTest::qWait(200);

        // Grid: cards, sections and the focus view.
        QQuickItem* grid = find(QStringLiteral("libraryGrid"));
        QVERIFY(grid);
        QVERIFY(!find(QStringLiteral("focusPicture")));
        QVERIFY(find(QStringLiteral("librarySection_favorites")));
        click(find(QStringLiteral("librarySection_favorites")));
        QTest::qWait(100);
        click(grid, {60, 80});
        QVERIFY(!window->property("viewerOpen").toBool());
        QVERIFY(find(QStringLiteral("librarySection_all")));
        click(find(QStringLiteral("librarySection_all")));
        QTest::qWait(100);
        click(grid, {60, 80});
        QTRY_VERIFY(find(QStringLiteral("focusPicture")));
        QCOMPARE(editor->mediaId(), clipId);
        QTRY_VERIFY_WITH_TIMEOUT(window->findChild<MpvItem*>() && window->findChild<MpvItem*>()->isLoaded(), 5000);
        QTRY_VERIFY(editor->durationMs() > 2000);

        // Full screen shows only the picture until the pointer reaches the bottom edge.
        const QSize windowed = window->size();
        QTest::keyClick(window, Qt::Key_F);
        QTRY_VERIFY(!find(QStringLiteral("focusPlayButton")));
        QTest::qWait(700);
        QTest::mouseMove(window, {window->width() / 2, window->height() / 3});
        QTest::mouseMove(window, {window->width() / 2 + 20, window->height() / 3});
        QTest::qWait(300);
        QVERIFY(!find(QStringLiteral("focusPlayButton")));
        QTest::mouseMove(window, {window->width() / 2, window->height() - 20});
        QTRY_VERIFY(find(QStringLiteral("focusPlayButton")));
        QVERIFY(!find(QStringLiteral("focusStrip")));
        QTest::mouseMove(window, {window->width() / 2, window->height() / 3});
        QTRY_VERIFY(!find(QStringLiteral("focusPlayButton")));
        MpvItem* watched = window->findChild<MpvItem*>();
        watched->pause();
        watched->seek(0);
        QTRY_VERIFY(watched->position() < 0.3);
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_VERIFY(watched->position() > 1);
        QCOMPARE(editor->mediaId(), clipId);
        click(find(QStringLiteral("focusNext")));
        QTRY_COMPARE(editor->mediaId(), extraId);
        QVERIFY(!find(QStringLiteral("focusPlayButton")));
        click(find(QStringLiteral("focusPrevious")));
        QTRY_COMPARE(editor->mediaId(), clipId);
        QTRY_VERIFY(editor->durationMs() > 2000);
        QTest::keyClick(window, Qt::Key_F);
        QTRY_VERIFY(find(QStringLiteral("focusStrip")));
        QTRY_COMPARE(window->size(), windowed);

        // Trimming on the waveform bar, then copying only that part.
        QQuickItem* bar = find(QStringLiteral("focusTrimBar"));
        QVERIFY(bar);
        const QPointF from = bar->mapToScene({2, bar->height() / 2});
        const QPointF to = bar->mapToScene({2 + bar->width() / 2, bar->height() / 2});
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, from.toPoint());
        for (int i = 1; i <= 4; ++i) {
            QTest::mouseMove(window, (from + (to - from) * i / 4.0).toPoint(), 20);
        }
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, to.toPoint());
        QVERIFY(editor->hasTrimRange());
        QVERIFY(std::abs(editor->trimStartMs() - editor->durationMs() / 2) < 60);
        QSignalSpy copied(core.findChild<ClipMedia*>(), &ClipMedia::copied);
        QVERIFY(find(QStringLiteral("focusCopyButton")));
        click(find(QStringLiteral("focusCopyButton")));
        QTRY_COMPARE_WITH_TIMEOUT(copied.count(), 1, 20000);

        // The copied part is a new clip in the trimmed section.
        const QList<MediaItem> afterCopy = core.database()->queryMedia();
        const auto part = std::find_if(afterCopy.cbegin(), afterCopy.cend(), [&](const MediaItem& item) {
            return item.mediaType == QStringLiteral("clip") && item.id != clipId && item.id != extraId;
        });
        QVERIFY(part != afterCopy.cend());
        // It starts at the key frame before the cut, the library shows how long it really is.
        const qint64 partMs = Thumbnailer::probeVideo(part->filePath).durationMs;
        QVERIFY(partMs > editor->trimmedDurationMs() - 200);
        QTRY_VERIFY(std::abs(core.database()->getById(part->id)->durationMs - partMs) < 50);
        QVERIFY(core.libraryModel()->deleteItem(part->id, true));
        QCOMPARE(editor->mediaId(), clipId);

        // The trim range follows the clip into the editor and back.
        const qint64 trimStart = editor->trimStartMs();
        QVERIFY(find(QStringLiteral("focusEditButton")));
        click(find(QStringLiteral("focusEditButton")));
        QCOMPARE(window->property("activeTab").toInt(), 3);
        QCOMPARE(editor->trimStartMs(), trimStart);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeTab").toInt(), 0);
        QTRY_VERIFY(find(QStringLiteral("focusPicture")));
        QCOMPARE(editor->mediaId(), clipId);

        // Neighbours, deleting and closing.
        QVERIFY(!find(QStringLiteral("focusPrevious"))->isEnabled());
        QVERIFY(find(QStringLiteral("focusNext")));
        click(find(QStringLiteral("focusNext")));
        QTRY_COMPARE(editor->mediaId(), extraId);
        QTest::keyClick(window, Qt::Key_Left, Qt::ShiftModifier);
        QTRY_COMPARE(editor->mediaId(), clipId);
        QTest::keyClick(window, Qt::Key_Right, Qt::ShiftModifier);
        QTRY_COMPARE(editor->mediaId(), extraId);
        QVERIFY(find(QStringLiteral("focusDeleteButton")));
        click(find(QStringLiteral("focusDeleteButton")));
        QTest::qWait(100);
        QVERIFY(QFileInfo::exists(extraPath));
        QVERIFY(find(QStringLiteral("focusDeleteButton")));
        click(find(QStringLiteral("focusDeleteButton")));
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(extraPath), 5000);
        QCOMPARE(editor->mediaId(), clipId);
        QVERIFY(QFileInfo::exists(realClipPath));
        QVERIFY(find(QStringLiteral("focusBackground")));
        click(find(QStringLiteral("focusBackground")), {10, 200});
        QTRY_VERIFY(!find(QStringLiteral("focusPicture")));
        QVERIFY(!editor->hasMedia());

        // Screenshots use the same view without the trim bar.
        QVERIFY(find(QStringLiteral("shotsTabButton")));
        click(find(QStringLiteral("shotsTabButton")));
        QTest::qWait(300);
        QVERIFY(find(QStringLiteral("libraryGrid")));
        click(find(QStringLiteral("libraryGrid")), {60, 80});
        QTRY_VERIFY(find(QStringLiteral("focusPicture")));
        QCOMPARE(editor->mediaId(), shotId);
        QVERIFY(!find(QStringLiteral("focusTrimBar")));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!find(QStringLiteral("focusPicture")));
        QVERIFY(find(QStringLiteral("clipsTabButton")));
        click(find(QStringLiteral("clipsTabButton")));
        QCOMPARE(window->property("activeTab").toInt(), 0);
    }

    core.showOsdNotification(
        QStringLiteral("Klip kaydedildi"),
        QStringLiteral("Son 60 sn başarıyla diske yazıldı."),
        QStringLiteral("success"));
    QVERIFY(core.isOsdVisible());
    QCoreApplication::processEvents();
    QTest::qWait(120);

    const bool savePreviews = qEnvironmentVariableIsSet("FRAGMAN_PREVIEW_DIR");
    const QString previewDir = qEnvironmentVariable("FRAGMAN_PREVIEW_DIR");
    if (savePreviews) {
        QDir().mkpath(previewDir);
        const QImage homeSnap = core.mainWindow()->grabWindow();
        QVERIFY(!homeSnap.isNull());
        QVERIFY(homeSnap.save(previewDir + QStringLiteral("/home_saas.png")));
    }

    core.dismissOsdNotification();
    QVERIFY(!core.isOsdVisible());

    if (savePreviews) {
        core.mainWindow()->setProperty("activeTab", 1);
        QCoreApplication::processEvents();
        QTest::qWait(140);
        const QImage capSnap = core.mainWindow()->grabWindow();
        QVERIFY(!capSnap.isNull());
        QVERIFY(capSnap.save(previewDir + QStringLiteral("/capture_saas.png")));
    }

    core.mainWindow()->setProperty("activeTab", 2);
    QCoreApplication::processEvents();
    QTest::qWait(150);
    if (savePreviews) {
        for (QQuickItem* item : core.mainWindow()->findChildren<QQuickItem*>()) {
            if (item && item->inherits("QQuickFlickable") && item->isVisible() && item->width() > 400) {
                item->setProperty("contentY", 240);
                break;
            }
        }
        QCoreApplication::processEvents();
        QTest::qWait(120);
        const QImage setSnap = core.mainWindow()->grabWindow();
        QVERIFY(!setSnap.isNull());
        QVERIFY(setSnap.save(previewDir + QStringLiteral("/settings_saas.png")));
    }

    QVERIFY(QMetaObject::invokeMethod(
        core.mainWindow(),
        "openInEditor",
        Q_ARG(QVariant, QVariant::fromValue(clipId))));
    QCOMPARE(core.mainWindow()->property("activeTab").toInt(), 3);

    QTRY_VERIFY_WITH_TIMEOUT(core.mainWindow()->findChild<MpvItem*>() != nullptr, 3000);
    auto* editorMpv = core.mainWindow()->findChild<MpvItem*>();
    QVERIFY(editorMpv != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(editorMpv->isLoaded(), 5000);
    editorMpv->pause();
    editorMpv->seek(1.1);
    QTest::qWait(200);

    core.editorController()->setTrimStartMs(400);
    core.editorController()->setTrimEndMs(2400);
    QVERIFY(core.editorController()->hasTrimRange());
    QCOMPARE(core.editorController()->trimmedDurationMs(), qint64(2000));

    editorMpv->previewTrackGainDb(1, -6.0);
    editorMpv->setTrackGainDb(1, 0.0);

    QVERIFY(QMetaObject::invokeMethod(core.mainWindow(), "toggleEditorFullscreen"));
    QTRY_VERIFY_WITH_TIMEOUT(core.mainWindow()->property("editorFullscreen").toBool(), 2000);
    QVERIFY(QMetaObject::invokeMethod(core.mainWindow(), "exitEditorFullscreen"));
    QTRY_VERIFY_WITH_TIMEOUT(!core.mainWindow()->property("editorFullscreen").toBool(), 2000);

    for (QQuickItem* item : core.mainWindow()->findChildren<QQuickItem*>()) {
        if (item && item->property("popoutActive").isValid()) {
            QVERIFY(QMetaObject::invokeMethod(item, "openPopoutPlayer"));
            QTRY_VERIFY_WITH_TIMEOUT(item->property("popoutActive").toBool(), 2000);
            QCoreApplication::processEvents();
            QTest::qWait(100);
            bool foundPopoutWindow = false;
            for (QWindow* w : QGuiApplication::topLevelWindows()) {
                if (w && w->objectName() == QStringLiteral("popoutPlayerWindow")) {
                    foundPopoutWindow = true;
                    w->close();
                    break;
                }
            }
            QVERIFY(foundPopoutWindow);
            QTRY_VERIFY_WITH_TIMEOUT(!item->property("popoutActive").toBool(), 2000);
            break;
        }
    }

    {
        QQuickWindow* window = core.mainWindow();
        const auto find = [window](const QString& name) -> QQuickItem* {
            for (QQuickItem* item : window->findChildren<QQuickItem*>()) {
                if (item->objectName() == name && item->isVisible()) {
                    return item;
                }
            }
            return nullptr;
        };
        const auto drag = [window](const QPointF& from, const QPointF& to) {
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, from.toPoint());
            for (int i = 1; i <= 4; ++i) {
                QTest::mouseMove(window, (from + (to - from) * i / 4.0).toPoint(), 20);
            }
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, to.toPoint());
        };
        const auto click = [window](QQuickItem* item) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, item->mapToScene(item->boundingRect().center()).toPoint());
        };
        MediaEditorController* editor = core.editorController();
        editor->resetTrim();
        QTest::qWait(300);

        QQuickItem* timeline = find(QStringLiteral("editorTimeline"));
        QVERIFY(timeline);
        const qreal middle = timeline->height() / 2;
        drag(timeline->mapToScene({4, middle}), timeline->mapToScene({4 + timeline->width() / 2, middle}));
        QVERIFY(editor->hasTrimRange());
        QVERIFY(std::abs(editor->trimStartMs() - editor->durationMs() / 2) < 60);

        QQuickItem* cropTab = find(QStringLiteral("editorTool_crop"));
        QVERIFY(cropTab);
        click(cropTab);
        editor->setCropNormalized(0.0, 0.0, 1.0, 0.8);
        QTRY_VERIFY(find(QStringLiteral("editorCropOverlay")));
        QQuickItem* overlay = find(QStringLiteral("editorCropOverlay"));
        drag(overlay->mapToScene({overlay->width() - 6, overlay->height() * 0.8 - 6}),
             overlay->mapToScene({overlay->width() / 2 - 6, overlay->height() / 2 - 6}));
        QVERIFY(std::abs(editor->cropW() - 0.5) < 0.05);
        QVERIFY(std::abs(editor->cropH() - 0.5) < 0.05);

        QVERIFY(core.configManager()->setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"),
                                               tempDir.filePath(QStringLiteral("editor_out"))));
        QSignalSpy exported(core.exportQueue(), &ExportQueue::jobCompleted);
        click(find(QStringLiteral("editorSaveButton")));
        QTRY_COMPARE_WITH_TIMEOUT(exported.count(), 1, 20000);
        const QString path = exported.at(0).at(1).toString();
        const Thumbnailer::VideoInfo info = Thumbnailer::probeVideo(path);
        QVERIFY(std::abs(info.width - editor->cropPixelRect().width()) <= 2);
        QVERIFY(std::abs(info.durationMs - editor->trimmedDurationMs()) < 200);
        editor->resetCrop();
        editor->resetTrim();
        for (const MediaItem& item : core.database()->queryMedia()) {
            if (QFileInfo(item.filePath) == QFileInfo(path)) {
                QVERIFY(core.libraryModel()->deleteItem(item.id, true));
            }
        }
    }

    core.libraryModel()->setTypeFilter(QStringLiteral("all"));
    QCOMPARE(core.editorController()->mediaTotalCount(), 2);
    const int initialPos = core.editorController()->mediaPositionIndex();
    QVERIFY(initialPos == 1 || initialPos == 2);
    if (initialPos == 1) {
        QVERIFY(!core.editorController()->hasPreviousMedia());
        QVERIFY(core.editorController()->hasNextMedia());
        QVERIFY(core.editorController()->openNextMedia());
        QCOMPARE(core.editorController()->mediaId(), shotId);
        QVERIFY(core.editorController()->isScreenshot());
        QCOMPARE(core.editorController()->mediaPositionIndex(), 2);
        QVERIFY(core.editorController()->hasPreviousMedia());
        QVERIFY(!core.editorController()->hasNextMedia());
        QVERIFY(core.editorController()->openPreviousMedia());
    } else {
        QVERIFY(core.editorController()->hasPreviousMedia());
        QVERIFY(!core.editorController()->hasNextMedia());
        QVERIFY(core.editorController()->openPreviousMedia());
        QCOMPARE(core.editorController()->mediaId(), shotId);
        QVERIFY(core.editorController()->isScreenshot());
        QCOMPARE(core.editorController()->mediaPositionIndex(), 1);
        QVERIFY(!core.editorController()->hasPreviousMedia());
        QVERIFY(core.editorController()->hasNextMedia());
        QVERIFY(core.editorController()->openNextMedia());
    }
    QCOMPARE(core.editorController()->mediaId(), clipId);
    QVERIFY(core.editorController()->isVideo());
    QTRY_VERIFY_WITH_TIMEOUT(editorMpv->isLoaded(), 5000);
    editorMpv->pause();

    if (savePreviews) {
        for (QQuickItem* item : core.mainWindow()->findChildren<QQuickItem*>()) {
            if (item && item->property("exportMode").isValid()) {
                item->setProperty("exportMode", QStringLiteral("target_size"));
                break;
            }
        }
        for (QQuickItem* item : core.mainWindow()->findChildren<QQuickItem*>()) {
            if (item && item->inherits("QQuickFlickable") && item->isVisible() && item->width() < 340) {
                item->setProperty("contentY", 170);
                break;
            }
        }
        QCoreApplication::processEvents();
        QTest::qWait(150);
        const QImage edSnap = core.mainWindow()->grabWindow();
        QVERIFY(!edSnap.isNull());
        QVERIFY(edSnap.save(previewDir + QStringLiteral("/editor_saas.png")));
    }

    if (core.thumbnailer()) {
        core.thumbnailer()->waitForDone();
    }

    QPointer<QQmlApplicationEngine> enginePtr(core.qmlEngine());
    QPointer<QQuickWindow> windowPtr(core.mainWindow());
    core.requestUiTeardown();
    QTRY_VERIFY_WITH_TIMEOUT(enginePtr.isNull() && windowPtr.isNull(), 3000);
    QVERIFY(!core.isWindowOpen());
}

void TestExport::testVaapiExportArgumentsAndLinuxAutostart()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    Database db;
    ConfigManager cfg(tempDir.filePath(QStringLiteral("cfg.json")));
    QVERIFY(cfg.load());
    ExportQueue queue(&db, nullptr, nullptr, &cfg);

    ExportQueue::Job targetJob;
    targetJob.id = 1;
    targetJob.sourcePath = tempDir.filePath(QStringLiteral("in.mp4"));
    targetJob.outputPath = tempDir.filePath(QStringLiteral("out.mp4"));
    targetJob.mode = ExportQueue::ExportMode::TargetSizeMp4;
    targetJob.startMs = 0;
    targetJob.endMs = 10000;
    targetJob.targetSizeMb = 20.0;
    targetJob.useGpuFast = true;
    targetJob.srcWidth = 1920;
    targetJob.srcHeight = 1080;
    targetJob.passIndex = 1;
    targetJob.totalPasses = 1;

    queue.setHardwareEncoderName(QStringLiteral("h264_vaapi"));
    const QStringList vaapiTargetArgs = queue.buildArgumentsForCurrentPass(targetJob);
    const int devIdx = vaapiTargetArgs.indexOf(QStringLiteral("-vaapi_device"));
    const int inputIdx = vaapiTargetArgs.indexOf(QStringLiteral("-i"));
    QVERIFY(devIdx >= 0 && inputIdx > devIdx);
    QCOMPARE(vaapiTargetArgs.value(devIdx + 1), QStringLiteral("/dev/dri/renderD128"));
    const int vfIdx = vaapiTargetArgs.indexOf(QStringLiteral("-vf"));
    QVERIFY(vfIdx >= 0);
    QVERIFY(vaapiTargetArgs.value(vfIdx + 1).endsWith(QStringLiteral("format=nv12,hwupload")));
    QVERIFY(!vaapiTargetArgs.contains(QStringLiteral("yuv420p")));
    const int cvIdx = vaapiTargetArgs.indexOf(QStringLiteral("-c:v"));
    QVERIFY(cvIdx >= 0);
    QCOMPARE(vaapiTargetArgs.value(cvIdx + 1), QStringLiteral("h264_vaapi"));

    ExportQueue::Job speedJob = targetJob;
    speedJob.mode = ExportQueue::ExportMode::LosslessTrim;
    speedJob.playbackSpeed = 1.5;
    speedJob.cropRect = QRect(100, 100, 800, 600);
    queue.setHardwareEncoderName(QStringLiteral("hevc_vaapi"));
    const QStringList vaapiSpeedArgs = queue.buildArgumentsForCurrentPass(speedJob);
    QVERIFY(vaapiSpeedArgs.indexOf(QStringLiteral("-vaapi_device")) >= 0);
    QVERIFY(vaapiSpeedArgs.indexOf(QStringLiteral("-vaapi_device")) < vaapiSpeedArgs.indexOf(QStringLiteral("-i")));
    const int speedVfIdx = vaapiSpeedArgs.indexOf(QStringLiteral("-vf"));
    QVERIFY(speedVfIdx >= 0);
    const QString speedVf = vaapiSpeedArgs.value(speedVfIdx + 1);
    QVERIFY(speedVf.contains(QStringLiteral("setpts=")));
    QVERIFY(speedVf.contains(QStringLiteral("crop=")));
    QVERIFY(speedVf.endsWith(QStringLiteral(",format=nv12,hwupload")));
    QVERIFY(!vaapiSpeedArgs.contains(QStringLiteral("yuv420p")));
    QCOMPARE(vaapiSpeedArgs.value(vaapiSpeedArgs.indexOf(QStringLiteral("-c:v")) + 1), QStringLiteral("hevc_vaapi"));

    ExportQueue::Job copyJob = targetJob;
    copyJob.mode = ExportQueue::ExportMode::LosslessTrim;
    const QStringList copyArgs = queue.buildArgumentsForCurrentPass(copyJob);
    QVERIFY(!copyArgs.contains(QStringLiteral("-vaapi_device")));

    queue.setHardwareEncoderName(QStringLiteral("h264_nvenc"));
    const QStringList nvencArgs = queue.buildArgumentsForCurrentPass(targetJob);
    QVERIFY(!nvencArgs.contains(QStringLiteral("-vaapi_device")));
    QCOMPARE(nvencArgs.value(nvencArgs.indexOf(QStringLiteral("-pix_fmt")) + 1), QStringLiteral("yuv420p"));

#ifdef __linux__
    const bool hadXdg = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
    const QByteArray prevXdg = qgetenv("XDG_CONFIG_HOME");
    const QString xdgRoot = tempDir.filePath(QStringLiteral("xdg_config"));
    QDir().mkpath(xdgRoot);
    qputenv("XDG_CONFIG_HOME", xdgRoot.toUtf8());

    {
        AppCore::Options opts;
        opts.instanceKey = QStringLiteral("Fragman_TestExport_Autostart_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
        opts.configFilePath = tempDir.filePath(QStringLiteral("autostart_cfg.json"));
        opts.logFilePath = tempDir.filePath(QStringLiteral("autostart.log"));
        opts.databasePath = tempDir.filePath(QStringLiteral("autostart.db"));
        opts.thumbnailCacheDir = tempDir.filePath(QStringLiteral("autostart_thumbs"));
        opts.enableTray = false;
        opts.enableNativeHotkeys = false;
        opts.enableNativeSystemIntegration = true;
        opts.scanLibraryOnStartup = false;
        opts.customBackend = std::make_shared<MockCaptureBackend>();

        AppCore core(opts);
        QVERIFY(core.acquireSingleInstanceLock());
        QVERIFY(core.initialize());

        const QString desktopFile = QDir(xdgRoot).filePath(QStringLiteral("autostart/fragman.desktop"));
        core.setStartWithSystem(true);
        QVERIFY(QFileInfo::exists(desktopFile));
        QFile f(desktopFile);
        QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString content = QString::fromUtf8(f.readAll());
        f.close();
        QVERIFY(content.contains(QStringLiteral("Type=Application")));
        QVERIFY(content.contains(QStringLiteral("Name=Fragman")));
        QVERIFY(content.contains(QStringLiteral("--minimized")));
        QVERIFY(content.contains(QStringLiteral("Icon=fragman")));
        QVERIFY(content.contains(QStringLiteral("X-GNOME-Autostart-enabled=true")));

        core.setStartWithSystem(false);
        QVERIFY(!QFileInfo::exists(desktopFile));
    }

    if (hadXdg) {
        qputenv("XDG_CONFIG_HOME", prevXdg);
    } else {
        qunsetenv("XDG_CONFIG_HOME");
    }
#endif
}

void TestExport::testExportFallbackNamingAndPartialCleanup()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString src = tempDir.filePath(QStringLiteral("clip.mp4"));
    if (!createSyntheticTestMp4(src)) {
        QSKIP("ffmpeg unavailable");
    }
    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("catalog.db"))));
    MediaItem item;
    item.filePath = src;
    item.fileName = QStringLiteral("clip.mp4");
    item.mediaType = QStringLiteral("clip");
    item.durationMs = 3200;
    item.fileSizeBytes = QFileInfo(src).size();
    item.width = 640;
    item.height = 360;
    const qint64 id = db.upsertMedia(item);

    ExportQueue queue(&db, nullptr, nullptr, nullptr);
    QSignalSpy completed(&queue, &ExportQueue::jobCompleted);
    QSignalSpy failed(&queue, &ExportQueue::jobFailed);
    const auto isX264 = [](const QString& path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) && f.readAll().contains("x264 - core");
    };

    QVERIFY(queue.enqueueAnimatedExport(id, 0, 1000, QStringLiteral("gif")) > 0);
    QVERIFY(queue.enqueueAnimatedExport(id, 0, 1000, QStringLiteral("gif")) > 0);
    QVERIFY(queue.waitForIdle());
    QCOMPARE(completed.count(), 2);
    const QString gifA = completed.at(0).at(1).toString();
    QVERIFY(gifA != completed.at(1).at(1).toString());
    const Thumbnailer::VideoInfo gifInfo = Thumbnailer::probeVideo(gifA);
    QCOMPARE(QSize(gifInfo.width, gifInfo.height), QSize(640, 360));

    queue.setHardwareEncoderName(QStringLiteral("h264_missing"));
    const QString cpuOut = tempDir.filePath(QStringLiteral("cpu.mp4"));
    QVERIFY(queue.enqueueTargetSizeExport(id, 0, 3000, 5.0, true, QRect(0, 0, 320, 180), cpuOut) > 0);
    QVERIFY(queue.waitForIdle());
    QCOMPARE(failed.count(), 0);
    QVERIFY(isX264(cpuOut));
    QCOMPARE(Thumbnailer::probeVideo(cpuOut).width, 320);
    ExportQueue::Job cropJob;
    cropJob.sourcePath = src;
    cropJob.outputPath = cpuOut;
    cropJob.mode = ExportQueue::ExportMode::AnimatedWebp;
    cropJob.endMs = 1000;
    cropJob.srcWidth = 640;
    cropJob.srcHeight = 360;
    cropJob.cropRect = QRect(0, 0, 320, 180);
    QVERIFY(queue.buildArgumentsForCurrentPass(cropJob).join(QLatin1Char(' ')).contains(QStringLiteral("crop=320:180:0:0")));

    queue.setHardwareEncoderName(QStringLiteral("h264_vaapi"));
    const QString hwOut = tempDir.filePath(QStringLiteral("hw.mp4"));
    QVERIFY(queue.enqueueTargetSizeExport(id, 0, 3000, 5.0, true, QRect(), hwOut) > 0);
    QVERIFY(queue.waitForIdle());
    QCOMPARE(failed.count(), 0);
    const Thumbnailer::VideoInfo hwInfo = Thumbnailer::probeVideo(hwOut);
    QCOMPARE(hwInfo.width, 640);
    QVERIFY(std::abs(hwInfo.durationMs - 3000) < 200);
    qInfo("h264_vaapi export used %s", isX264(hwOut) ? "the libx264 fallback" : "the GPU");

    const QString cancelled = tempDir.filePath(QStringLiteral("cancelled.gif"));
    QSignalSpy started(&queue, &ExportQueue::jobStarted);
    const int job = queue.enqueueAnimatedExport(id, 0, 3000, QStringLiteral("gif"), 960, 30, QRect(), cancelled);
    QVERIFY(job > 0);
    QTRY_COMPARE(started.count(), 1);
    QVERIFY(queue.cancelJob(job));
    QVERIFY(queue.waitForIdle());
    QVERIFY(!QFileInfo::exists(cancelled));

    QVERIFY(QFile::resize(src, 2000));
    const QString broken = tempDir.filePath(QStringLiteral("broken.mp4"));
    QVERIFY(queue.enqueueTargetSizeExport(id, 0, 3000, 5.0, false, QRect(), broken) > 0);
    QVERIFY(queue.waitForIdle());
    QCOMPARE(failed.count(), 1);
    QVERIFY(!QFileInfo::exists(broken));
    QVERIFY(QFileInfo::exists(src));
}

void TestExport::testTrackMixAndCropReachTheOutput()
{
    const QString ffmpeg = Thumbnailer::resolveFfmpegExecutable();
    QVERIFY(!ffmpeg.isEmpty());
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString src = tempDir.filePath(QStringLiteral("tracks.mp4"));

    // Track 1 is the mix of everything, track 2 is loud and track 3 is silent.
    QProcess proc;
    proc.start(ffmpeg, {QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("error"),
        QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("testsrc2=size=640x360:rate=30:duration=2"),
        QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("sine=frequency=440:duration=2"),
        QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("anullsrc=r=44100:cl=mono:d=2"),
        QStringLiteral("-map"), QStringLiteral("0:v"), QStringLiteral("-map"), QStringLiteral("1:a"),
        QStringLiteral("-map"), QStringLiteral("1:a"), QStringLiteral("-map"), QStringLiteral("2:a"),
        QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-preset"), QStringLiteral("ultrafast"),
        QStringLiteral("-c:a"), QStringLiteral("aac"), src});
    QVERIFY(proc.waitForFinished(25000));
    QCOMPARE(proc.exitCode(), 0);

    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("tracks.db"))));
    MediaItem item;
    item.filePath = src;
    item.fileName = QStringLiteral("tracks.mp4");
    item.mediaType = QStringLiteral("clip");
    item.gameName = QStringLiteral("VALORANT");
    item.createdAtMs = 1700000000000LL;
    item.durationMs = 2000;
    item.width = 640;
    item.height = 360;
    const qint64 id = db.upsertMedia(item);

    const auto track = [](int trackId, bool enabled, double gainDb) {
        return QVariantMap{{QStringLiteral("id"), trackId}, {QStringLiteral("enabled"), enabled}, {QStringLiteral("gainDb"), gainDb}};
    };
    const auto audible = [](const QString& path) {
        const QByteArray levels = ClipMedia::readWaveform(path);
        return std::any_of(levels.cbegin(), levels.cend(), [](char level) { return static_cast<uchar>(level) > 8; });
    };

    ExportQueue queue(&db, nullptr, nullptr, nullptr);
    QSignalSpy failed(&queue, &ExportQueue::jobFailed);
    const auto run = [&](const QString& name, const QRect& crop, const QVariantList& tracks) {
        const QString out = tempDir.filePath(name);
        queue.enqueueLosslessTrim(id, 0, 2000, out, 1.0, 100.0, false, false, crop, tracks);
        queue.waitForIdle();
        return out;
    };

    const QString untouched = run(QStringLiteral("untouched.mp4"), {}, {track(2, true, 0), track(3, true, 0)});
    QVERIFY(audible(untouched));
    const QString loudOnly = run(QStringLiteral("loud.mp4"), {}, {track(2, true, 3), track(3, false, 0)});
    QVERIFY(audible(loudOnly));
    const QString silentOnly = run(QStringLiteral("silent.mp4"), {}, {track(2, false, 0), track(3, true, 0)});
    QVERIFY(!audible(silentOnly));
    const QString cropped = run(QStringLiteral("cropped.mp4"), QRect(100, 0, 200, 360), {track(2, true, -6), track(3, true, 0)});
    QVERIFY(audible(cropped));
    const Thumbnailer::VideoInfo info = Thumbnailer::probeVideo(cropped);
    QCOMPARE(QSize(info.width, info.height), QSize(200, 360));
    QCOMPARE(Thumbnailer::probeVideo(silentOnly).width, 640);

    const QString sized = tempDir.filePath(QStringLiteral("sized.mp4"));
    QVERIFY(queue.enqueueTargetSizeExport(id, 0, 2000, 5.0, false, {}, sized, 1.0, 100.0, false,
                                          {track(2, false, 0), track(3, true, 0)}) > 0);
    QVERIFY(queue.waitForIdle());
    QVERIFY(!audible(sized));
    QCOMPARE(failed.count(), 0);
}

void TestExport::testClipsAreMergedInOrder()
{
    const QString ffmpeg = Thumbnailer::resolveFfmpegExecutable();
    if (ffmpeg.isEmpty()) {
        QSKIP("ffmpeg is not available");
    }
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("merge.db"))));

    const auto clip = [&](const QString& name, const QString& picture, const QString& game, bool sound) {
        const QString path = tempDir.filePath(name);
        QStringList args{QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), picture + QStringLiteral(":duration=2")};
        if (sound) {
            args << QStringLiteral("-f") << QStringLiteral("lavfi") << QStringLiteral("-i")
                 << QStringLiteral("sine=frequency=440:sample_rate=48000:duration=2");
        }
        args << QStringLiteral("-c:v") << QStringLiteral("libx264") << QStringLiteral("-preset") << QStringLiteral("ultrafast")
             << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p") << QStringLiteral("-c:a") << QStringLiteral("aac") << path;
        QProcess proc;
        proc.start(ffmpeg, args);
        proc.waitForFinished(25000);
        const Thumbnailer::VideoInfo info = Thumbnailer::probeVideo(path);
        MediaItem item;
        item.filePath = path;
        item.fileName = name;
        item.mediaType = QStringLiteral("clip");
        item.gameName = game;
        item.createdAtMs = 1700000000000LL;
        item.durationMs = 2000;
        item.width = info.width;
        item.height = info.height;
        return db.upsertMedia(item);
    };
    const qint64 red = clip(QStringLiteral("it's red.mp4"), QStringLiteral("color=c=red:size=640x360:rate=30"), QStringLiteral("VALORANT"), true);
    const qint64 blue = clip(QStringLiteral("blue.mp4"), QStringLiteral("color=c=blue:size=640x360:rate=30"), QStringLiteral("VALORANT"), true);
    const qint64 green = clip(QStringLiteral("green.mp4"), QStringLiteral("color=c=green:size=320x240:rate=60"), QStringLiteral("CS2"), false);

    ExportQueue queue(&db, nullptr, nullptr, nullptr);
    QSignalSpy completed(&queue, &ExportQueue::jobCompleted);
    QSignalSpy failed(&queue, &ExportQueue::jobFailed);
    const auto merge = [&](const QVariantList& ids) {
        const qsizetype before = completed.count();
        if (queue.enqueueMerge(ids) == 0 || !queue.waitForIdle() || completed.count() != before + 1) {
            return QString();
        }
        return db.queryMedia().isEmpty() ? QString() : completed.last().at(1).toString();
    };
    const auto colorAt = [&](const QString& path, const QString& second) {
        QProcess proc;
        proc.start(ffmpeg, {QStringLiteral("-loglevel"), QStringLiteral("error"), QStringLiteral("-ss"), second,
            QStringLiteral("-i"), path, QStringLiteral("-frames:v"), QStringLiteral("1"), QStringLiteral("-vf"),
            QStringLiteral("scale=1:1"), QStringLiteral("-f"), QStringLiteral("rawvideo"),
            QStringLiteral("-pix_fmt"), QStringLiteral("rgb24"), QStringLiteral("-")});
        proc.waitForFinished(25000);
        const QByteArray rgb = proc.readAllStandardOutput();
        return rgb.size() < 3 ? QColor() : QColor(static_cast<uchar>(rgb[0]), static_cast<uchar>(rgb[1]), static_cast<uchar>(rgb[2]));
    };

    QCOMPARE(queue.enqueueMerge({red}), 0);

    // Recorded alike, the picture is joined untouched.
    const QString alike = merge({blue, red});
    QVERIFY(QFileInfo::exists(alike));
    QVERIFY(std::abs(Thumbnailer::probeVideo(alike).durationMs - 4000) < 150);
    QVERIFY(colorAt(alike, QStringLiteral("1")).blue() > 200);
    QVERIFY(colorAt(alike, QStringLiteral("3")).red() > 200);
    QCOMPARE(db.getByPath(alike)->gameName, QStringLiteral("VALORANT"));

    // Different sizes and a clip without sound still end up in one file.
    const QString mixed = merge({green, red, blue});
    QVERIFY(QFileInfo::exists(mixed));
    const Thumbnailer::VideoInfo info = Thumbnailer::probeVideo(mixed);
    QCOMPARE(QSize(info.width, info.height), QSize(640, 360));
    QVERIFY(std::abs(info.durationMs - 6000) < 150);
    QVERIFY(colorAt(mixed, QStringLiteral("3")).red() > 200);
    QVERIFY(colorAt(mixed, QStringLiteral("5")).blue() > 200);
    QVERIFY(db.getByPath(mixed)->gameName != QStringLiteral("VALORANT"));
    QCOMPARE(failed.count(), 0);
}

void TestExport::testHdrClip()
{
    const QString ffmpeg = Thumbnailer::resolveFfmpegExecutable();
    if (ffmpeg.isEmpty()) {
        QSKIP("ffmpeg is not available");
    }
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("hdr.db"))));

    const auto clip = [&](const QString& name, const QString& picture, const QString& pixels) {
        const QString path = tempDir.filePath(name);
        QProcess proc;
        proc.start(ffmpeg, {QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), picture,
            QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-preset"), QStringLiteral("ultrafast"),
            QStringLiteral("-pix_fmt"), pixels, path});
        proc.waitForFinished(25000);
        MediaItem item;
        item.filePath = path;
        item.fileName = name;
        item.mediaType = QStringLiteral("clip");
        item.createdAtMs = 1700000000000LL;
        item.durationMs = 2000;
        item.width = 640;
        item.height = 360;
        return db.upsertMedia(item);
    };
    // Grey at 100 nits, which is 170 of 255 on an ordinary screen. Shown without conversion it would be 129.
    const qint64 hdrClip = clip(QStringLiteral("hdr.mp4"), QStringLiteral(
        "color=c=black:s=640x360:r=30:d=2,format=yuv420p10le,geq=lum=509:cb=512:cr=512,"
        "setparams=range=tv:color_primaries=bt2020:color_trc=smpte2084:colorspace=bt2020nc"), QStringLiteral("yuv420p10le"));
    const qint64 plainClip = clip(QStringLiteral("plain.mp4"),
        QStringLiteral("color=c=0x282828:s=640x360:r=30:d=2"), QStringLiteral("yuv420p"));
    const QString hdrPath = db.getById(hdrClip)->filePath;
    if (!Thumbnailer::probeVideo(hdrPath).hdr) {
        QSKIP("this ffmpeg cannot write a 10 bit clip");
    }
    QVERIFY(!Thumbnailer::probeVideo(db.getById(plainClip)->filePath).hdr);

    const auto greyAt = [&](const QString& path, const QString& second) {
        QProcess proc;
        proc.start(ffmpeg, {QStringLiteral("-loglevel"), QStringLiteral("error"), QStringLiteral("-ss"), second,
            QStringLiteral("-i"), path, QStringLiteral("-frames:v"), QStringLiteral("1"), QStringLiteral("-vf"),
            QStringLiteral("scale=1:1"), QStringLiteral("-f"), QStringLiteral("rawvideo"),
            QStringLiteral("-pix_fmt"), QStringLiteral("rgb24"), QStringLiteral("-")});
        proc.waitForFinished(25000);
        const QByteArray rgb = proc.readAllStandardOutput();
        return rgb.size() < 3 ? -1 : static_cast<int>(static_cast<uchar>(rgb[1]));
    };
    const auto isNear = [](int value, int wanted) { return std::abs(value - wanted) <= 5; };

    const QString thumbnail = tempDir.filePath(QStringLiteral("hdr.webp"));
    QVERIFY(Thumbnailer::generateVideoThumbnail(hdrPath, thumbnail, ffmpeg));
    QVERIFY(isNear(qGreen(QImage(thumbnail).pixel(100, 100)), 170));

    ExportQueue queue(&db, nullptr, nullptr, nullptr);
    QSignalSpy completed(&queue, &ExportQueue::jobCompleted);
    const auto finished = [&](int job) {
        const qsizetype before = completed.count();
        return job != 0 && queue.waitForIdle() && completed.count() == before + 1 ? completed.last().at(1).toString() : QString();
    };
    const QString sized = finished(queue.enqueueTargetSizeExport(hdrClip, 0, 2000, 5.0, false));
    QVERIFY(isNear(greyAt(sized, QStringLiteral("1")), 170));
    QVERIFY(!Thumbnailer::probeVideo(sized).hdr);

    const QString gif = finished(queue.enqueueAnimatedExport(hdrClip, 0, 2000, QStringLiteral("gif"), 320, 10));
    QVERIFY(isNear(greyAt(gif, QStringLiteral("1")), 170));

    const QString merged = finished(queue.enqueueMerge({hdrClip, plainClip}));
    QVERIFY(isNear(greyAt(merged, QStringLiteral("1")), 170));
    QVERIFY(isNear(greyAt(merged, QStringLiteral("3")), 40));

    // A plain trim copies the picture and stays HDR.
    QVERIFY(Thumbnailer::probeVideo(finished(queue.enqueueLosslessTrim(hdrClip, 0, 1500))).hdr);

    // The colour table lives below the user's name, which may hold anything.
    const QString odd = tempDir.filePath(QStringLiteral("o'n [a], b;c"));
    QVERIFY(QDir().mkpath(odd));
    const QString table = odd + QStringLiteral("/t.cube");
    QFile file(table);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("LUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n");
    file.close();
    QProcess proc;
    proc.start(ffmpeg, {QStringLiteral("-loglevel"), QStringLiteral("error"), QStringLiteral("-i"), hdrPath,
        QStringLiteral("-vf"), QStringLiteral("format=gbrp10le,lut3d=file=%1").arg(hdr::escapeFilterPath(table)),
        QStringLiteral("-frames:v"), QStringLiteral("1"), QStringLiteral("-f"), QStringLiteral("null"), QStringLiteral("-")});
    QVERIFY(proc.waitForFinished(25000));
    QCOMPARE(proc.exitCode(), 0);
}

QTEST_MAIN(TestExport)
#include "test_export.moc"
