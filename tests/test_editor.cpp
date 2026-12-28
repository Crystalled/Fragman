#include "capture/ICaptureBackend.h"
#include "core/AppCore.h"
#include "core/ConfigManager.h"
#include "core/HotkeyManager.h"
#include "editor/MediaEditorController.h"
#include "editor/MpvItem.h"
#include "library/FileTrash.h"
#include "library/ClipMedia.h"
#include "library/Database.h"
#include "library/LibraryModel.h"
#include "library/Thumbnailer.h"

#include <QApplication>
#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QUuid>
#include <QVariant>
#include <QVariantMap>
#include <QtTest>

#include <algorithm>
#include <clocale>
#include <cmath>
#include <memory>

using namespace fragman;

namespace {

class MockCaptureBackend final : public ICaptureBackend {
public:
    bool likelyGame = false;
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
            likelyGame,
            likelyGame,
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

QImage makeArtwork(int width, int height, const QColor& c1, const QColor& c2, const QString& label = {})
{
    QImage img(width, height, QImage::Format_ARGB32);
    QPainter p(&img);
    QLinearGradient grad(0, 0, width, height);
    grad.setColorAt(0.0, c1);
    grad.setColorAt(1.0, c2);
    p.fillRect(0, 0, width, height, grad);

    p.setPen(QColor(255, 255, 255, 36));
    for (int x = 0; x < width; x += 64) {
        p.drawLine(x, 0, x, height);
    }
    for (int y = 0; y < height; y += 64) {
        p.drawLine(0, y, width, y);
    }
    if (!label.isEmpty()) {
        p.setPen(QColor(244, 244, 246));
        QFont f(QStringLiteral("Inter"), std::max(12, height / 14), QFont::DemiBold);
        p.setFont(f);
        p.drawText(QRect(0, 0, width, height), Qt::AlignCenter, label);
    }
    return img;
}

bool generateSyntheticMultiTrackMp4(const QString& outputPath, int durationSec = 3)
{
    const QString ffmpeg = Thumbnailer::resolveFfmpegExecutable();
    if (ffmpeg.isEmpty()) {
        return false;
    }

    QDir().mkpath(QFileInfo(outputPath).absolutePath());
    const QStringList args{
        QStringLiteral("-y"),
        QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"), QStringLiteral("testsrc2=size=640x360:rate=30:duration=%1").arg(durationSec),
        QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"), QStringLiteral("sine=frequency=440:duration=%1").arg(durationSec),
        QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"), QStringLiteral("sine=frequency=660:duration=%1").arg(durationSec),
        QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"), QStringLiteral("sine=frequency=880:duration=%1").arg(durationSec),
        QStringLiteral("-map"), QStringLiteral("0:v"),
        QStringLiteral("-map"), QStringLiteral("1:a"),
        QStringLiteral("-map"), QStringLiteral("2:a"),
        QStringLiteral("-map"), QStringLiteral("3:a"),
        QStringLiteral("-metadata:s:a:0"), QStringLiteral("handler_name=All Audio"),
        QStringLiteral("-metadata:s:a:0"), QStringLiteral("title=All Audio"),
        QStringLiteral("-metadata:s:a:1"), QStringLiteral("handler_name=Oyun Sesi"),
        QStringLiteral("-metadata:s:a:1"), QStringLiteral("title=Oyun Sesi"),
        QStringLiteral("-metadata:s:a:2"), QStringLiteral("handler_name=Mikrofon"),
        QStringLiteral("-metadata:s:a:2"), QStringLiteral("title=Mikrofon"),
        QStringLiteral("-c:v"), QStringLiteral("libx264"),
        QStringLiteral("-g"), QStringLiteral("60"),
        QStringLiteral("-keyint_min"), QStringLiteral("60"),
        QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
        QStringLiteral("-c:a"), QStringLiteral("aac"),
        QStringLiteral("-shortest"),
        outputPath,
    };

    QProcess proc;
    proc.start(ffmpeg, args);
    if (!proc.waitForFinished(25000)) {
        proc.kill();
        return false;
    }
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0 && QFileInfo::exists(outputPath);
}

}

class TestEditor : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void testDatabaseBookmarksCrud();
    void testMpvAudioMixFilterAndLiveMultiTrackPlayback();
    void testEditorControllerCropResizeAndBookmarks();
    void testHomeMetricsAndEditorUiPreview();
};

void TestEditor::initTestCase()
{
    std::setlocale(LC_NUMERIC, "C");
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    qApp->setQuitOnLastWindowClosed(false);
}

void TestEditor::testDatabaseBookmarksCrud()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("bookmarks.db"))));

    MediaItem clip;
    clip.filePath = tempDir.filePath(QStringLiteral("valorant_clip.mp4"));
    clip.fileName = QStringLiteral("valorant_clip.mp4");
    clip.mediaType = QStringLiteral("clip");
    clip.gameName = QStringLiteral("VALORANT");
    clip.createdAtMs = 1700000000000LL;
    clip.durationMs = 30000;
    clip.fileSizeBytes = 10 * 1024 * 1024;
    clip.width = 1920;
    clip.height = 1080;

    const qint64 mediaId = db.upsertMedia(clip);
    QVERIFY(mediaId > 0);

    const qint64 bmLate = db.addBookmark(mediaId, 14500, QStringLiteral("Clutch kill"));
    const qint64 bmEarly = db.addBookmark(mediaId, 3200, QStringLiteral("Round start"));
    QVERIFY(bmLate > 0);
    QVERIFY(bmEarly > 0);

    const QList<BookmarkItem> ordered = db.bookmarksForMedia(mediaId);
    QCOMPARE(ordered.size(), 2);
    QCOMPARE(ordered.at(0).id, bmEarly);
    QCOMPARE(ordered.at(0).timestampMs, qint64(3200));
    QCOMPARE(ordered.at(0).label, QStringLiteral("Round start"));
    QCOMPARE(ordered.at(1).id, bmLate);
    QCOMPARE(ordered.at(1).timestampMs, qint64(14500));

    QVERIFY(db.deleteBookmark(bmEarly));
    QCOMPARE(db.bookmarksForMedia(mediaId).size(), 1);

    QVERIFY(db.deleteMedia(mediaId));
    QVERIFY(db.bookmarksForMedia(mediaId).isEmpty());
}

void TestEditor::testMpvAudioMixFilterAndLiveMultiTrackPlayback()
{
    QCOMPARE(MpvItem::buildAudioMixFilter({}), QString());

    MpvItem::AudioTrackEntry t1{1, QStringLiteral("Oyun Sesi"), QStringLiteral("und"), QStringLiteral("aac"), 2, true, 0.0};
    MpvItem::AudioTrackEntry t2{2, QStringLiteral("Mikrofon"), QStringLiteral("und"), QStringLiteral("aac"), 2, true, -6.0};
    MpvItem::AudioTrackEntry t3{3, QStringLiteral("Discord"), QStringLiteral("und"), QStringLiteral("aac"), 2, false, 0.0};

    QCOMPARE(MpvItem::buildAudioMixFilter({t1}), QString());
    QCOMPARE(
        MpvItem::buildAudioMixFilter({t1, t2, t3}),
        QStringLiteral("[aid1]volume=0.0dB[a0];[aid2]volume=-6.0dB[a1];[aid3]volume=0[a2];"
                       "[a0][a1][a2]amix=inputs=3:duration=longest:normalize=0[ao]"));

    t3.enabled = true;
    const QString threeTrackMix = MpvItem::buildAudioMixFilter({t1, t2, t3});
    QVERIFY(threeTrackMix.contains(QStringLiteral("amix=inputs=3:duration=longest:normalize=0[ao]")));

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString mp4Path = tempDir.filePath(QStringLiteral("multi_audio_test.mkv"));
    if (!generateSyntheticMultiTrackMp4(mp4Path, 3)) {
        QSKIP("ffmpeg unavailable or failed to generate synthetic MP4");
    }
    const QByteArray levels = ClipMedia::readWaveform(mp4Path);
    QCOMPARE(levels.size(), 360);
    QVERIFY(std::any_of(levels.cbegin(), levels.cend(), [](char level) { return static_cast<uchar>(level) > 20; }));

    QQuickWindow hostWindow;
    hostWindow.resize(640, 360);
    hostWindow.show();

    auto* mpv = new MpvItem(hostWindow.contentItem());
    mpv->setWidth(640);
    mpv->setHeight(360);
    QVERIFY(mpv->isAvailable());

    QCOMPARE(mpv->hwdecDisabled(), true);
    mpv->setHwdecDisabled(false);
    QCOMPARE(mpv->hwdecDisabled(), false);
    mpv->setHwdecDisabled(true);
    QCOMPARE(mpv->hwdecDisabled(), true);

    QSignalSpy loadedSpy(mpv, &MpvItem::loadedChanged);
    mpv->setSource(QUrl::fromLocalFile(mp4Path));
    QTRY_VERIFY_WITH_TIMEOUT(mpv->isLoaded() && loadedSpy.count() >= 1, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(mpv->audioTracks().size() == 2, 5000);
    QTest::qWait(250);
    QVERIFY2(mpv->position() < 0.25,
             qPrintable(QStringLiteral("Expected initial clip position < 0.25s, got %1s").arg(mpv->position())));

    const QVariantList tracks = mpv->audioTracks();
    QCOMPARE(tracks.size(), 2);
    QCOMPARE(tracks.at(0).toMap().value(QStringLiteral("title")).toString(), QStringLiteral("Oyun Sesi"));
    QCOMPARE(tracks.at(1).toMap().value(QStringLiteral("title")).toString(), QStringLiteral("Mikrofon"));

    mpv->setTrimStartSec(0.5);
    mpv->setTrimEndSec(1.2);
    mpv->setTrimRangeActive(true);
    QTRY_VERIFY_WITH_TIMEOUT(mpv->position() >= 0.40 && mpv->position() <= 1.25, 2000);
    mpv->play();
    QTest::qWait(1050);
    QVERIFY2(mpv->isPlaying(), "Expected trim-range loop to stay playing inside trim bar");
    QVERIFY2(mpv->position() >= 0.40 && mpv->position() <= 1.30,
             qPrintable(QStringLiteral("Expected looped position inside [0.40, 1.30], got %1s").arg(mpv->position())));
    mpv->pause();
    mpv->setTrimRangeActive(false);

    mpv->setTrackGainDb(tracks.at(1).toMap().value(QStringLiteral("id")).toInt(), -6.0);
    QCoreApplication::processEvents();
    const QVariantList updatedTracks = mpv->audioTracks();
    QVERIFY(std::abs(updatedTracks.at(1).toMap().value(QStringLiteral("gainDb")).toDouble() - (-6.0)) < 0.05);

    QCOMPARE(MpvItem::maxPanForZoom(1.0), qreal(0.0));
    QCOMPARE(MpvItem::maxPanForZoom(2.0), qreal(0.25));
    mpv->zoomBy(2.0);
    QVERIFY(std::abs(mpv->zoomLevel() - 2.0) < 0.01);
    mpv->panBy(0.15, -0.10);
    QVERIFY(std::abs(mpv->panX() - 0.15) < 0.01);
    QVERIFY(std::abs(mpv->panY() - (-0.10)) < 0.01);

    mpv->panBy(0.9, -0.9);
    QCOMPARE(mpv->panX(), qreal(0.25));
    QCOMPARE(mpv->panY(), qreal(-0.25));
    mpv->panBy(-0.9, 0.9);
    QCOMPARE(mpv->panX(), qreal(-0.25));
    QCOMPARE(mpv->panY(), qreal(0.25));

    mpv->zoomAt(1.5, 0.0, 1.0);
    const qreal maxPanAt3 = MpvItem::maxPanForZoom(mpv->zoomLevel());
    QVERIFY(std::abs(mpv->zoomLevel() - 3.0) < 0.01);
    QVERIFY(mpv->panX() >= -maxPanAt3 - 1e-6 && mpv->panX() <= maxPanAt3 + 1e-6);
    QVERIFY(mpv->panY() >= -maxPanAt3 - 1e-6 && mpv->panY() <= maxPanAt3 + 1e-6);

    mpv->zoomAt(0.5, 0.0, 1.0);
    const qreal maxPanAt15 = MpvItem::maxPanForZoom(mpv->zoomLevel());
    QVERIFY(std::abs(mpv->zoomLevel() - 1.5) < 0.01);
    QVERIFY(mpv->panX() >= -maxPanAt15 - 1e-6 && mpv->panX() <= maxPanAt15 + 1e-6);
    QVERIFY(mpv->panY() >= -maxPanAt15 - 1e-6 && mpv->panY() <= maxPanAt15 + 1e-6);

    mpv->resetZoomPan();
    QCOMPARE(mpv->zoomLevel(), qreal(1.0));
    QCOMPARE(mpv->panX(), qreal(0.0));
    QCOMPARE(mpv->panY(), qreal(0.0));

    mpv->pause();
    mpv->seek(0.5);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(mpv->position() - 0.5) < 0.1, 3000);
    QTest::qWait(50);
    const double beforePos = mpv->position();
    mpv->stepFrameForward();
    QTRY_VERIFY_WITH_TIMEOUT(mpv->position() >= beforePos, 3000);

    mpv->setPlaybackSpeed(0.1);
    QVERIFY(std::abs(mpv->playbackSpeed() - 0.25) < 0.01);
    mpv->setPlaybackSpeed(5.0);
    QVERIFY(std::abs(mpv->playbackSpeed() - 2.0) < 0.01);
    mpv->setPlaybackSpeed(1.5);
    QVERIFY(std::abs(mpv->playbackSpeed() - 1.5) < 0.01);

    const QImage rendered = hostWindow.grabWindow();
    QVERIFY(!rendered.isNull());

    mpv->stop();
    QVERIFY(std::abs(mpv->playbackSpeed() - 1.0) < 0.01);
}

void TestEditor::testEditorControllerCropResizeAndBookmarks()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("editor.db"))));
    ConfigManager cfg(tempDir.filePath(QStringLiteral("config.json")));
    QVERIFY(cfg.load());
    cfg.setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), tempDir.filePath(QStringLiteral("Captures")));
    cfg.setValue(QStringLiteral("screenshot"), QStringLiteral("format"), QStringLiteral("png"));
    cfg.setValue(QStringLiteral("screenshot"), QStringLiteral("autoCopyToClipboard"), false);

    Thumbnailer thumb(tempDir.filePath(QStringLiteral("thumbs")));
    LibraryModel model(&db);
    MediaEditorController editor(&db, &model, &thumb, &cfg);

    const QString srcShot = tempDir.filePath(QStringLiteral("shot_1920x1080.png"));
    QVERIFY(makeArtwork(1920, 1080, QColor("#18324a"), QColor("#090b0f"), QStringLiteral("BOSS")).save(srcShot, "PNG"));

    MediaItem shot;
    shot.filePath = srcShot;
    shot.fileName = QStringLiteral("shot_1920x1080.png");
    shot.mediaType = QStringLiteral("screenshot");
    shot.gameName = QStringLiteral("Elden Ring");
    shot.createdAtMs = 1700000010000LL;
    shot.width = 1920;
    shot.height = 1080;
    shot.fileSizeBytes = QFileInfo(srcShot).size();
    const qint64 shotId = db.upsertMedia(shot);
    QVERIFY(shotId > 0);
    model.reload();

    QVERIFY(editor.openMedia(shotId));
    QVERIFY(editor.hasMedia());
    QVERIFY(editor.isScreenshot());
    QVERIFY(!editor.isVideo());
    QCOMPARE(editor.width(), 1920);
    QCOMPARE(editor.height(), 1080);

    editor.setCropNormalized(0.25, 0.25, 0.50, 0.50);
    QVERIFY(editor.cropEnabled());
    QCOMPARE(editor.cropPixelRect(), QRect(480, 270, 960, 540));
    QCOMPARE(editor.cropDimensionsText(), QStringLiteral("960 \u00D7 540"));

    const QString editedPath = editor.saveEditedScreenshot(640, 360, false);
    QVERIFY(!editedPath.isEmpty());
    QVERIFY(QFileInfo::exists(editedPath));
    const QImageReader editedReader(editedPath);
    QCOMPARE(editedReader.size(), QSize(640, 360));
    QCOMPARE(db.totalCount(), 2);
    thumb.waitForDone();

    QVERIFY(editor.openMedia(shotId));
    const QImage beforeMark(srcShot);
    const QVariantMap boxStroke{
        {QStringLiteral("tool"), QStringLiteral("box")},
        {QStringLiteral("color"), QStringLiteral("#00FF00")},
        {QStringLiteral("points"), QVariantList{
            QVariantMap{{QStringLiteral("x"), 0.25}, {QStringLiteral("y"), 0.25}},
            QVariantMap{{QStringLiteral("x"), 0.75}, {QStringLiteral("y"), 0.75}}}}};
    const QString markedPath = editor.saveMarkup({boxStroke});
    QVERIFY(!markedPath.isEmpty() && markedPath != srcShot);
    QCOMPARE(QImage(markedPath).size(), QSize(1920, 1080));
    QVERIFY(QImage(markedPath).pixelColor(480, 540).green() > 200);
    QCOMPARE(QImage(srcShot), beforeMark);
    QCOMPARE(db.totalCount(), 3);
    thumb.waitForDone();
    QVERIFY(QFile::remove(markedPath));
    QVERIFY(db.deleteMedia(db.getByPath(markedPath)->id));
    model.reload();
    QVERIFY(editor.openMedia(shotId));

    editor.applyAspectCrop(1.0);
    QVERIFY(editor.cropEnabled());
    QCOMPARE(editor.cropPixelRect().width(), editor.cropPixelRect().height());
    editor.resetCrop();
    QVERIFY(!editor.cropEnabled());

    const QString overwritten = editor.saveEditedScreenshot(320, 180, true);
    QCOMPARE(overwritten, srcShot);
    QCOMPARE(editor.width(), 320);
    QCOMPARE(editor.height(), 180);
    QVERIFY(!editor.cropEnabled());
    QCOMPARE(QImageReader(srcShot).size(), QSize(320, 180));
    thumb.waitForDone();

    MediaItem vid;
    vid.filePath = tempDir.filePath(QStringLiteral("clip.mp4"));
    vid.fileName = QStringLiteral("clip.mp4");
    vid.mediaType = QStringLiteral("clip");
    vid.gameName = QStringLiteral("VALORANT");
    vid.createdAtMs = 1700000020000LL;
    vid.durationMs = 45000;
    vid.width = 1920;
    vid.height = 1080;
    const qint64 vidId = db.upsertMedia(vid);
    QVERIFY(editor.openMedia(vidId));
    QVERIFY(editor.isVideo());
    QVERIFY(!editor.isScreenshot());

    const qint64 bm1 = editor.addBookmark(5000, QStringLiteral("Entry"));
    const qint64 bm2 = editor.addBookmark(18500, QStringLiteral("Triple"));
    QVERIFY(bm1 > 0 && bm2 > 0);
    QCOMPARE(editor.bookmarks().size(), 2);
    QCOMPARE(editor.nextBookmarkMs(0), qint64(5000));
    QCOMPARE(editor.nextBookmarkMs(5200), qint64(18500));
    QCOMPARE(editor.prevBookmarkMs(20000), qint64(18500));
    QCOMPARE(editor.prevBookmarkMs(18500), qint64(5000));
    QVERIFY(editor.removeBookmark(bm1));
    QCOMPARE(editor.bookmarks().size(), 1);
    editor.addBookmark(7000);
    editor.clearBookmarks();
    QVERIFY(editor.bookmarks().isEmpty());
    QCOMPARE(editor.nextBookmarkMs(0), qint64(-1));

    // The player knows the length better than the library, even when almost nothing is left of the clip.
    editor.setTrimRangeMs(10000, 20000);
    editor.syncDurationMs(120);
    QVERIFY(editor.trimStartMs() >= 0 && editor.trimEndMs() <= 120);
    editor.setTrimRangeMs(0, 5000);
    QCOMPARE(editor.trimEndMs(), qint64(120));
    QCOMPARE(db.getById(vidId)->durationMs, qint64(120));

    const QString tinyPath = tempDir.filePath(QStringLiteral("tiny.png"));
    QImage tinyImage(1, 1, QImage::Format_RGB32);
    tinyImage.fill(Qt::red);
    QVERIFY(tinyImage.save(tinyPath));
    MediaItem tiny;
    tiny.filePath = tinyPath;
    tiny.fileName = QStringLiteral("tiny.png");
    tiny.mediaType = QStringLiteral("screenshot");
    tiny.createdAtMs = 1700000030000LL;
    tiny.width = 1;
    tiny.height = 1;
    QVERIFY(editor.openMedia(db.upsertMedia(tiny)));
    QVERIFY(!editor.cropPixelRect().isEmpty());
    const QString huge = editor.saveEditedScreenshot(200, 60000, false);
    QVERIFY(!huge.isEmpty());
    QVERIFY(QImageReader(huge).size().height() <= 16384);
    thumb.waitForDone();
}

void TestEditor::testHomeMetricsAndEditorUiPreview()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    auto backend = std::make_shared<MockCaptureBackend>();
    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Test_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.databasePath = tempDir.filePath(QStringLiteral("library.db"));
    opts.thumbnailCacheDir = tempDir.filePath(QStringLiteral("thumbnails"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.scanLibraryOnStartup = false;
    opts.watchdogIntervalMs = 5000;
    opts.customBackend = backend;

    opts.enableNativeSystemIntegration = false;

    AppCore core(opts);
    QVERIFY(core.initialize());
    const QString capRoot = tempDir.filePath(QStringLiteral("Captures"));
    QDir().mkpath(capRoot);
    core.configManager()->setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), capRoot);

    QCOMPARE(core.statusText(), QStringLiteral("Ready"));
    QVERIFY(!core.statusText().contains(QStringLiteral("VRAM")));

    QVERIFY(!core.captureDriveFreeText().isEmpty());
    QCOMPARE(core.shouldDisableHwDecode(), false);
    QVERIFY(core.toggleReplayArm());
    QCOMPARE(core.shouldDisableHwDecode(), true);
    QCOMPARE(core.statusText(), QStringLiteral("Instant Replay"));
    QVERIFY(core.toggleReplayArm());
    QCOMPARE(core.replayArmed(), false);
    QCOMPARE(core.shouldDisableHwDecode(), false);
    QCOMPARE(core.statusText(), QStringLiteral("Ready"));
    backend->likelyGame = true;
    QCOMPARE(core.shouldDisableHwDecode(), true);
    core.setDisableHwDecodeDuringGame(false);
    QCOMPARE(core.shouldDisableHwDecode(), false);
    core.setDisableHwDecodeDuringGame(true);
    backend->likelyGame = false;

    const QString valorantDir = QDir(capRoot).filePath(QStringLiteral("VALORANT"));
    const QString eldenDir = QDir(capRoot).filePath(QStringLiteral("Elden Ring"));
    QDir().mkpath(valorantDir);
    QDir().mkpath(eldenDir);

    const QString mp4Path = QDir(valorantDir).filePath(QStringLiteral("VALORANT_clutch_23-10.mkv"));
    const bool hasMp4 = generateSyntheticMultiTrackMp4(mp4Path, 3);
    if (!hasMp4) {
        QFile stub(mp4Path);
        QVERIFY(stub.open(QIODevice::WriteOnly));
        stub.write("mp4-stub");
    }

    const QString shotPath = QDir(eldenDir).filePath(QStringLiteral("EldenRing_boss_arena.png"));
    QVERIFY(makeArtwork(1920, 1080, QColor("#2a2210"), QColor("#0d0c08"), QStringLiteral("ELDEN RING")).save(shotPath, "PNG"));

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    auto seedEntry = [&](const QString& game,
                         const QString& filePath,
                         const QString& type,
                         qint64 ageMs,
                         qint64 durationMs,
                         qint64 sizeBytes,
                         bool fav,
                         const QColor& c1,
                         const QColor& c2) -> qint64 {
        MediaItem item;
        item.filePath = filePath;
        item.fileName = QFileInfo(filePath).fileName();
        item.mediaType = type;
        item.gameName = game;
        item.createdAtMs = now - ageMs;
        item.durationMs = durationMs;
        item.fileSizeBytes = sizeBytes;
        item.width = 1920;
        item.height = 1080;
        item.favorite = fav;
        const qint64 id = core.database()->upsertMedia(item);
        const QString thumbPath = core.thumbnailer()->thumbnailPathFor(id);
        makeArtwork(320, 180, c1, c2, game).save(thumbPath, "WEBP", 85);
        core.database()->updateThumbnailPath(id, thumbPath);
        return id;
    };

    const qint64 valorantId = seedEntry(
        QStringLiteral("VALORANT"), mp4Path, QStringLiteral("clip"),
        60000, 3000, 38LL * 1024 * 1024, true, QColor("#4a1825"), QColor("#150b12"));
    const qint64 eldenId = seedEntry(
        QStringLiteral("Elden Ring"), shotPath, QStringLiteral("screenshot"),
        180000, 0, QFileInfo(shotPath).size(), true, QColor("#2a2210"), QColor("#0d0c08"));

    struct StubSpec {
        QString game;
        QString file;
        QString type;
        qint64 ageMs;
        qint64 durationMs;
        qint64 sizeBytes;
        QColor c1;
        QColor c2;
    };
    const QList<StubSpec> extraSeeds{
        {QStringLiteral("Counter-Strike 2"), QStringLiteral("CS2_mirage_ace.mp4"), QStringLiteral("clip"), 300000, 58000, 52LL * 1024 * 1024, QColor("#382b12"), QColor("#12100a")},
        {QStringLiteral("Cyberpunk 2077"), QStringLiteral("CP2077_nightcity_run.mp4"), QStringLiteral("recording"), 420000, 184000, 146LL * 1024 * 1024, QColor("#103542"), QColor("#0a141d")},
    };
    for (const auto& s : extraSeeds) {
        const QString gameDir = QDir(capRoot).filePath(s.game);
        QDir().mkpath(gameDir);
        const QString path = QDir(gameDir).filePath(s.file);
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("preview-stub");
        f.close();
        seedEntry(s.game, path, s.type, s.ageMs, s.durationMs, s.sizeBytes, false, s.c1, s.c2);
    }

    core.libraryModel()->reload();

    core.openWindow();
    QVERIFY(core.isWindowOpen());
    QCOMPARE(core.mainWindow()->property("activeTab").toInt(), 4);
    QCoreApplication::processEvents();
    QTest::qWait(200);

    const bool savePreviews = qEnvironmentVariableIsSet("FRAGMAN_PREVIEW_DIR");
    const QString previewDir = qEnvironmentVariable("FRAGMAN_PREVIEW_DIR");

    if (savePreviews) {
        QDir().mkpath(previewDir);
        const QImage homeSnap = core.mainWindow()->grabWindow();
        QVERIFY(!homeSnap.isNull());
        QVERIFY(homeSnap.save(previewDir + QStringLiteral("/home_view.png")));

        core.mainWindow()->setProperty("activeTab", 1);
        QCoreApplication::processEvents();
        QTest::qWait(150);
        const QImage capSnap = core.mainWindow()->grabWindow();
        QVERIFY(!capSnap.isNull());
        QVERIFY(capSnap.save(previewDir + QStringLiteral("/capture_view.png")));

        core.mainWindow()->setProperty("activeTab", 2);
        QCoreApplication::processEvents();
        QTest::qWait(150);
        const QImage setSnap = core.mainWindow()->grabWindow();
        QVERIFY(!setSnap.isNull());
        QVERIFY(setSnap.save(previewDir + QStringLiteral("/settings_view.png")));
    }

    QVERIFY(QMetaObject::invokeMethod(
        core.mainWindow(),
        "openInEditor",
        Q_ARG(QVariant, QVariant::fromValue(valorantId))));
    QCOMPARE(core.mainWindow()->property("activeTab").toInt(), 3);
    QVERIFY(core.editorController()->isVideo());
    core.editorController()->addBookmark(900, QStringLiteral("\u0130lk Kill"));
    core.editorController()->addBookmark(2100, QStringLiteral("Clutch"));
    core.editorController()->setCurrentPlaybackMs(4250);
    QCOMPARE(core.editorController()->currentPlaybackMs(), static_cast<qint64>(4250));
    core.hotkeyManager()->triggerAction(HotkeyManager::HotkeyAction::AddBookmark);
    QCOMPARE(core.editorController()->bookmarks().size(), 3);
    QCOMPARE(core.editorController()->bookmarks().at(2).toMap().value(QStringLiteral("timestampMs")).toLongLong(),
             static_cast<qint64>(4250));

    QTRY_VERIFY_WITH_TIMEOUT(core.mainWindow()->findChild<MpvItem*>() != nullptr, 3000);
    auto* editorMpv = core.mainWindow()->findChild<MpvItem*>();
    QVERIFY(editorMpv != nullptr);
    if (hasMp4) {
        QTRY_VERIFY_WITH_TIMEOUT(editorMpv->isLoaded(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editorMpv->audioTracks().size() >= 2, 5000);
        editorMpv->pause();
        editorMpv->seek(1.2);
        QTest::qWait(250);
    }

    if (savePreviews) {
        const QImage editorSnap = core.mainWindow()->grabWindow();
        QVERIFY(!editorSnap.isNull());
        QVERIFY(editorSnap.save(previewDir + QStringLiteral("/editor_view.png")));
    }

    QVERIFY(QMetaObject::invokeMethod(
        core.mainWindow(),
        "openInEditor",
        Q_ARG(QVariant, QVariant::fromValue(eldenId))));
    QCOMPARE(core.mainWindow()->property("activeTab").toInt(), 3);
    QVERIFY(core.editorController()->isScreenshot());
    QCOMPARE(core.editorController()->currentPlaybackMs(), static_cast<qint64>(0));
    QTRY_VERIFY_WITH_TIMEOUT(core.mainWindow()->findChild<MpvItem*>() == nullptr, 3000);

    QPointer<QQmlApplicationEngine> enginePtr(core.qmlEngine());
    QPointer<QQuickWindow> windowPtr(core.mainWindow());
    core.requestUiTeardown();
    QTRY_VERIFY_WITH_TIMEOUT(enginePtr.isNull() && windowPtr.isNull(), 3000);
    QVERIFY(!core.isWindowOpen());
}

QTEST_MAIN(TestEditor)
#include "test_editor.moc"
