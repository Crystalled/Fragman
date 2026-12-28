#include "capture/ICaptureBackend.h"
#include "capture/ScreenshotService.h"
#include "core/AppCore.h"
#include "core/ConfigManager.h"
#include "core/HotkeyManager.h"
#include "library/FileTrash.h"
#include "capture/Markup.h"
#include "library/ClipMedia.h"
#include "library/Database.h"
#include "library/GameNames.h"
#include "library/LibraryModel.h"
#include "library/MediaText.h"
#include "library/Thumbnailer.h"

#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>

#include <sqlite3.h>

#include <memory>

using namespace fragman;

namespace {

class MockGameBackend final : public ICaptureBackend {
public:
    bool initialize(const CaptureConfig&) override { return true; }
    void shutdown() override {}
    bool armReplay(int, int) override { return true; }
    void disarmReplay() override {}
    bool saveReplay() override { return true; }
    bool startRecording() override { return true; }
    void stopRecording() override {}
    std::vector<AudioSourceInfo> enumerateAudioSources() override { return {}; }
    ActiveWindowInfo getActiveWindow() override
    {
        return ActiveWindowInfo{"VALORANT  ", "VALORANT-Win64-Shipping.exe", "", 1920, 1080, true, true};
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

    p.setPen(QColor(255, 255, 255, 40));
    for (int x = 0; x < width; x += 48) {
        p.drawLine(x, 0, x, height);
    }
    if (!label.isEmpty()) {
        p.setPen(QColor(244, 244, 246));
        QFont f(QStringLiteral("Inter"), std::max(12, height / 14), QFont::DemiBold);
        p.setFont(f);
        p.drawText(QRect(0, 0, width, height), Qt::AlignCenter, label);
    }
    return img;
}

}

class TestLibrary : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void testDatabaseCrudFilterSortAndBookmarks();
    void testThumbnailerImageAndVideoWebp();
    void testScreenshotServiceGeometrySaveAndClipboard();
    void testLibraryModelFilterSearchMultiSelectDelete();
    void testAppCoreEndToEndAndUiPreview();
    void testScanRunsInTheBackground();
    void testRescanKeepsMetadataAndPruneSparesDetachedDrives();
    void testLibraryReloadIsIncremental();
    void testChildEnvironmentStripsAppImagePaths();
    void testGameNames();
    void testTitlesAndDates();
    void testOldLibraryGameNamesAreCleaned();
    void testSectionsSourcesAndFollowers();
    void testSessions();
    void testBackdropIsSmallAndOpaque();
    void testTrash();
    void testEraseForGood();
    void testFolderOfOneGame();
    void testDrawingOnAScreenshot();
};

void TestLibrary::initTestCase()
{
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    qApp->setQuitOnLastWindowClosed(false);
}

void TestLibrary::testTrash()
{
    QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("clips/VALORANT/VALORANT_2026-01-02_10-00-00.mp4"));
    const auto write = [](const QString& path) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile out(path);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write("clip");
    };
    write(file);
    Database db;
    QVERIFY(db.open(dir.filePath(QStringLiteral("library.db"))));
    QCOMPARE(db.scanDirectory(dir.filePath(QStringLiteral("clips")), true), 1);
    const qint64 id = db.getByPath(file)->id;
    QVERIFY(db.setFavorite(id, true));
    QVERIFY(db.addBookmark(id, 500) > 0);

    LibraryModel library(&db);
    LibraryModel clips(&db);
    clips.setTypeFilter(QStringLiteral("video"));
    clips.follow(&library);
    library.reload();

#ifdef _WIN32
    {
        QSignalSpy failed(&clips, &LibraryModel::removeFailed);
        QFile used(file);
        QVERIFY(used.open(QIODevice::ReadOnly));
        QVERIFY(!clips.deleteItem(id, true, true));
        QCOMPARE(failed.count(), 0);
        QVERIFY(!clips.deleteItem(id));
        clips.toggleSelection(id);
        QCOMPARE(clips.deleteSelected(), 0);
        QCOMPARE(failed.count(), 2);
        QCOMPARE(clips.count(), 1);
    }
#endif
    QVERIFY(clips.deleteItem(id));
    QVERIFY(!QFileInfo::exists(file));
    QCOMPARE(library.count() + clips.count() + db.totalCount(), 0);
    QCOMPARE(clips.sectionCounts().value(QStringLiteral("trash")).toInt(), 1);
    // Neither a scan nor the cleanup after it brings the file back or forgets it.
    db.scanDirectory(dir.filePath(QStringLiteral("clips")), true);
    QCOMPARE(db.pruneMissingFiles(), 0);
    QCOMPARE(db.queryMedia().size() + db.trashedMedia().size(), 1);

    clips.setSection(QStringLiteral("trash"));
    QCOMPARE(clips.count(), 1);
    QVERIFY(clips.itemAt(0).value(QStringLiteral("trashed")).toBool());

    // Another clip took the name in the meantime.
    write(file);
    QVERIFY(clips.restoreItem(id));
    const auto back = db.getById(id);
    QCOMPARE(back->fileName, QStringLiteral("VALORANT_2026-01-02_10-00-00 (2).mp4"));
    QVERIFY(QFileInfo::exists(back->filePath) && QFileInfo::exists(file));
    QVERIFY(back->favorite && back->deletedAtMs == 0);
    QCOMPARE(db.bookmarksForMedia(id).size(), 1);
    QCOMPARE(clips.count(), 0);

    // A library that starts over finds what is in the trash.
    QVERIFY(clips.deleteItem(id));
    const QString kept = db.getById(id)->filePath;
    Database other;
    QVERIFY(other.open(dir.filePath(QStringLiteral("other.db"))));
    other.scanDirectory(dir.filePath(QStringLiteral("clips")), true);
    QCOMPARE(other.queryMedia().size(), 1);
    QCOMPARE(other.trashedMedia().size(), 1);
    // Files in the trash of other programs are not taken over.
    write(dir.filePath(QStringLiteral("clips/.trash/family.mp4")));
    write(dir.filePath(QStringLiteral("clips/.fragman-trash/notes.txt")));
    QCOMPARE(other.scanDirectory(dir.filePath(QStringLiteral("clips")), true), 0);
    QCOMPARE(other.trashedMedia().size(), 1);
    QCOMPARE(other.trashedMedia().first().gameName, QStringLiteral("VALORANT"));

    QCOMPARE(clips.emptyTrash(), 1);
    QVERIFY(!QFileInfo::exists(kept) && !db.getById(id));
    QVERIFY(QFileInfo::exists(file));
}

void TestLibrary::testEraseForGood()
{
    QTemporaryDir dir;
    Database db;
    QVERIFY(db.open(dir.filePath(QStringLiteral("library.db"))));
    QList<qint64> ids;
    for (int i = 0; i < 4; ++i) {
        QFile out(dir.filePath(QStringLiteral("VALORANT_2026-01-02_10-00-0%1.mp4").arg(i)));
        QVERIFY(out.open(QIODevice::WriteOnly) && out.write("clip") > 0);
    }
    QCOMPARE(db.scanDirectory(dir.path(), false), 4);
    for (const MediaItem& item : db.queryMedia()) {
        ids.append(item.id);
    }
    LibraryModel library(&db);
    library.reload();

    // A copy elsewhere never replaces what is already there.
    ClipMedia media(&db, nullptr, &library, dir.filePath(QStringLiteral("cache")));
    QSignalSpy saved(&media, &ClipMedia::copySaved);
    QTemporaryDir desktop;
    media.saveCopy(ids[3], desktop.path());
    media.saveCopy(ids[3], desktop.path());
    QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 2, 5000);
    QCOMPARE(QDir(desktop.path()).entryList(QDir::Files).size(), 2);

    QVERIFY(library.eraseItem(ids[0]));
    library.toggleSelection(ids[1]);
    library.toggleSelection(ids[2]);
    QCOMPARE(library.eraseSelected(), 2);
    QCOMPARE(db.trashedMedia().size(), 0);
    QCOMPARE(db.totalCount(), 1);
    QCOMPARE(QDir(dir.path()).entryList({QStringLiteral("*.mp4")}, QDir::Files).size(), 1);

    // One after another, and the page may be closed right away.
    for (int i = 4; i < 7; ++i) {
        QFile out(dir.filePath(QStringLiteral("VALORANT_2026-01-02_10-00-0%1.mp4").arg(i)));
        QVERIFY(out.open(QIODevice::WriteOnly) && out.write("clip") > 0);
    }
    QCOMPARE(db.scanDirectory(dir.path(), false), 3);
    ids.clear();
    for (const MediaItem& item : db.queryMedia()) {
        ids.append(item.id);
    }
    {
        LibraryModel page(&db);
        page.reload();
        QSignalSpy done(&page, &LibraryModel::leavingDone);
        page.removeSoon(ids[0], true);
        page.removeSoon(ids[1], false);
        QVERIFY(page.isLeaving(ids[0]) && page.isLeaving(ids[1]) && !page.isLeaving(ids[2]));
        QTRY_COMPARE(done.count(), 2);
        QCOMPARE(db.totalCount(), 2);
        QCOMPARE(db.trashedMedia().size(), 1);
        page.removeSoon(ids[2], true);
    }
    QVERIFY(!db.getById(ids[2]));

#ifndef _WIN32
    const QString link = dir.filePath(QStringLiteral("link.mp4"));
    QVERIFY(QFile::link(dir.filePath(QStringLiteral("nowhere.mp4")), link));
    QVERIFY(fragman::file_trash::erase(link));
    QVERIFY(!QFileInfo(link).isSymLink());
#endif
}

void TestLibrary::testDrawingOnAScreenshot()
{
    QTemporaryDir dir;
    ConfigManager config(dir.filePath(QStringLiteral("config.json")));
    config.setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), dir.path());
    config.setValue(QStringLiteral("screenshot"), QStringLiteral("autoCopyToClipboard"), false);
    config.setValue(QStringLiteral("screenshot"), QStringLiteral("format"), QStringLiteral("png"));
    ScreenshotService service(&config);
    service.setFrameProvider([]() {
        QImage frame(400, 200, QImage::Format_RGB32);
        frame.fill(Qt::black);
        return frame;
    });
    QImage image = service.grabForEditing().image;
    QCOMPARE(image.size(), QSize(400, 200));
    QVERIFY(!QDir(dir.filePath(QStringLiteral("Screenshots"))).exists());

    const auto stroke = [](const char* tool, qreal x1, qreal y1, qreal x2, qreal y2) {
        return QVariantMap{{QStringLiteral("tool"), QString::fromLatin1(tool)}, {QStringLiteral("color"), QStringLiteral("#ff0000")},
                           {QStringLiteral("points"), QVariantList{QVariantMap{{QStringLiteral("x"), x1}, {QStringLiteral("y"), y1}},
                                                                   QVariantMap{{QStringLiteral("x"), x2}, {QStringLiteral("y"), y2}}}}};
    };
    markup::paint(image, {stroke("fill", 0.0, 0.0, 0.2, 0.2), stroke("circle", 0.5, 0.2, 0.7, 0.6), stroke("line", 0.0, 0.9, 1.0, 0.9)});
    const ScreenshotService::CaptureResult saved = service.saveEdited(image);
    QVERIFY(saved.ok);
    const QImage written(saved.filePath);
    const auto red = [&](int x, int y) { return written.pixelColor(x, y).red() > 200; };
    QVERIFY(red(20, 20));
    // Only the outline of the circle.
    QVERIFY(red(240, 40) && !red(240, 80) && !red(202, 42));
    QVERIFY(red(300, 180) && !red(300, 160));
}

void TestLibrary::testFolderOfOneGame()
{
    // Files of the user in the same folder stay out of the library and so out of reach of the storage limit.
    QTemporaryDir dir;
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("below")));
    for (const char* name : {"VALORANT_2026-01-02_10-00-00.mp4", "holiday.mp4", "2024-01-01 12-00-00.mkv",
                             "photo.jpg", "below/VALORANT_2026-01-02_11-00-00.mp4"}) {
        QFile out(dir.filePath(QString::fromLatin1(name)));
        QVERIFY(out.open(QIODevice::WriteOnly) && out.write("clip") > 0);
    }
    Database db;
    QVERIFY(db.open(dir.filePath(QStringLiteral("library.db"))));
    QCOMPARE(db.scanDirectory(dir.path(), false, true), 1);
    QCOMPARE(db.queryMedia().first().gameName, QStringLiteral("VALORANT"));
}

void TestLibrary::testDatabaseCrudFilterSortAndBookmarks()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("catalog.db"))));
    QVERIFY(db.isOpen());

    MediaItem a;
    a.filePath = tempDir.filePath(QStringLiteral("Valorant/clip_1.mp4"));
    a.fileName = QStringLiteral("clip_1.mp4");
    a.mediaType = QStringLiteral("clip");
    a.gameName = QStringLiteral("Valorant");
    a.createdAtMs = 1000;
    a.durationMs = 45000;
    a.fileSizeBytes = 25 * 1024 * 1024;
    a.width = 1920;
    a.height = 1080;

    MediaItem b;
    b.filePath = tempDir.filePath(QStringLiteral("CS2/rec_2.mp4"));
    b.fileName = QStringLiteral("rec_2.mp4");
    b.mediaType = QStringLiteral("recording");
    b.gameName = QStringLiteral("CS2");
    b.createdAtMs = 3000;
    b.durationMs = 120000;
    b.fileSizeBytes = 80 * 1024 * 1024;
    b.width = 2560;
    b.height = 1440;
    b.favorite = true;

    MediaItem c;
    c.filePath = tempDir.filePath(QStringLiteral("EldenRing/shot_100%_boss.png"));
    c.fileName = QStringLiteral("shot_100%_boss.png");
    c.mediaType = QStringLiteral("screenshot");
    c.gameName = QStringLiteral("Elden Ring");
    c.createdAtMs = 2000;
    c.fileSizeBytes = 2 * 1024 * 1024;
    c.width = 3440;
    c.height = 1440;

    const qint64 idA = db.upsertMedia(a);
    const qint64 idB = db.upsertMedia(b);
    const qint64 idC = db.upsertMedia(c);
    QVERIFY(idA > 0 && idB > 0 && idC > 0);
    QCOMPARE(db.totalCount(), 3);
    QCOMPARE(db.distinctGames(), (QStringList{QStringLiteral("CS2"), QStringLiteral("Elden Ring"), QStringLiteral("Valorant")}));

    b.fileSizeBytes = 82 * 1024 * 1024;
    QCOMPARE(db.upsertMedia(b), idB);
    QVERIFY(db.getById(idB)->favorite);

    MediaQuery videoQuery;
    videoQuery.typeFilter = QStringLiteral("video");
    videoQuery.sortOrder = QStringLiteral("date_desc");
    const auto videos = db.queryMedia(videoQuery);
    QCOMPARE(videos.size(), 2);
    QCOMPARE(videos.at(0).id, idB);
    QCOMPARE(videos.at(1).id, idA);

    MediaQuery favQuery;
    favQuery.typeFilter = QStringLiteral("favorites");
    QCOMPARE(db.queryMedia(favQuery).size(), 1);

    MediaQuery searchWildcard;
    searchWildcard.searchText = QStringLiteral("100%");
    const auto wildHits = db.queryMedia(searchWildcard);
    QCOMPARE(wildHits.size(), 1);
    QCOMPARE(wildHits.at(0).id, idC);

    MediaQuery sizeAsc;
    sizeAsc.sortOrder = QStringLiteral("size_asc");
    QCOMPARE(db.queryMedia(sizeAsc).at(0).id, idC);

    QVERIFY(db.setFavorite(idA, true));
    QCOMPARE(db.queryMedia(favQuery).size(), 2);

    QCOMPARE(db.deleteMediaBatch({idA, idC}), 2);
    QCOMPARE(db.totalCount(), 1);

    const qint64 idA2 = db.upsertMedia(a);
    const qint64 idC2 = db.upsertMedia(c);
    QVERIFY(idA2 > 0 && idC2 > 0);
    const Database::LibraryStats stats = db.libraryStats();
    QCOMPARE(stats.count, 3);
    QCOMPARE(stats.totalSizeBytes, a.fileSizeBytes + b.fileSizeBytes + c.fileSizeBytes);

    const QString scanDir = tempDir.filePath(QStringLiteral("ScanDir"));
    QVERIFY(QDir().mkpath(scanDir));
    QVERIFY(makeArtwork(640, 360, QColor("#222"), QColor("#444")).save(QDir(scanDir).filePath(QStringLiteral("scan_shot.png")), "PNG"));
    QFile scanClip(QDir(scanDir).filePath(QStringLiteral("scan_clip.mp4")));
    QVERIFY(scanClip.open(QIODevice::WriteOnly));
    scanClip.write("clipdata");
    scanClip.close();
    QCOMPARE(db.scanDirectory(scanDir, false), 2);
    QCOMPARE(db.scanDirectory(scanDir, false), 0);
}

void TestLibrary::testThumbnailerImageAndVideoWebp()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString srcPng = tempDir.filePath(QStringLiteral("source.png"));
    QVERIFY(makeArtwork(1920, 1080, QColor("#18324a"), QColor("#0d151e"), QStringLiteral("Test")).save(srcPng, "PNG"));

    const QString destWebp = tempDir.filePath(QStringLiteral("cache/1.webp"));
    QVERIFY(Thumbnailer::generateImageThumbnail(srcPng, destWebp, 320, 180));
    QVERIFY(QFileInfo::exists(destWebp));
    QImage thumb(destWebp);
    QCOMPARE(thumb.size(), QSize(320, 180));

    // Screenshots keep their shape, and small ones are not blown up.
    const QString tallPng = tempDir.filePath(QStringLiteral("tall.png"));
    QVERIFY(makeArtwork(400, 1600, QColor("#18324a"), QColor("#0d151e"), QString()).save(tallPng, "PNG"));
    QVERIFY(Thumbnailer::generateImageThumbnail(tallPng, destWebp, 320, 180));
    QCOMPARE(QImage(destWebp).size(), QSize(45, 180));
    const QString tinyPng = tempDir.filePath(QStringLiteral("tiny.png"));
    QVERIFY(makeArtwork(90, 50, QColor("#18324a"), QColor("#0d151e"), QString()).save(tinyPng, "PNG"));
    QVERIFY(Thumbnailer::generateImageThumbnail(tinyPng, destWebp, 320, 180));
    QCOMPARE(QImage(destWebp).size(), QSize(90, 50));

    Thumbnailer thumbnailer(tempDir.filePath(QStringLiteral("async_cache")));
    QSignalSpy readySpy(&thumbnailer, &Thumbnailer::thumbnailReady);
    thumbnailer.requestThumbnail(42, srcPng, QStringLiteral("screenshot"));
    QTRY_COMPARE_WITH_TIMEOUT(readySpy.count(), 1, 5000);
    QCOMPARE(readySpy.at(0).at(0).toLongLong(), 42LL);
    QVERIFY(QFileInfo::exists(readySpy.at(0).at(1).toString()));

    const QString ffmpeg = Thumbnailer::resolveFfmpegExecutable();
    if (!ffmpeg.isEmpty()) {
        const QString sampleMp4 = tempDir.filePath(QStringLiteral("sample.mp4"));
        QProcess proc;
        proc.start(ffmpeg, {
            QStringLiteral("-y"),
            QStringLiteral("-f"), QStringLiteral("lavfi"),
            QStringLiteral("-i"), QStringLiteral("color=c=#1e4030:s=640x360:d=1.5"),
            QStringLiteral("-c:v"), QStringLiteral("libx264"),
            QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
            sampleMp4
        });
        QVERIFY(proc.waitForFinished(10000));
        if (proc.exitCode() == 0 && QFileInfo::exists(sampleMp4)) {
            const QString videoThumb = tempDir.filePath(QStringLiteral("cache/video.webp"));
            QVERIFY(Thumbnailer::generateVideoThumbnail(sampleMp4, videoThumb, ffmpeg, 320, 180));
            QImage vt(videoThumb);
            QCOMPARE(vt.size(), QSize(320, 180));
        }
    }
}

void TestLibrary::testScreenshotServiceGeometrySaveAndClipboard()
{
    const QRect multiBounds(-1920, 0, 3840, 1080);
    QCOMPARE(
        ScreenshotService::normalizeSelectionRect(QPoint(-500, 300), QPoint(-100, 500), multiBounds),
        QRect(-500, 300, 400, 200));
    QCOMPARE(
        ScreenshotService::normalizeSelectionRect(QPoint(-100, 500), QPoint(-500, 300), multiBounds),
        QRect(-500, 300, 400, 200));
    QCOMPARE(
        ScreenshotService::normalizeSelectionRect(QPoint(100, 500), QPoint(500, 300), multiBounds),
        QRect(100, 300, 400, 200));
    QVERIFY(ScreenshotService::normalizeSelectionRect(QPoint(100, 100), QPoint(102, 102), multiBounds).isEmpty());

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    ConfigManager cfg(tempDir.filePath(QStringLiteral("config.json")));
    QVERIFY(cfg.load());
    QVERIFY(cfg.setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), tempDir.filePath(QStringLiteral("Captures"))));
    QVERIFY(cfg.setValue(QStringLiteral("storage"), QStringLiteral("subfolderByGame"), true));

    MockGameBackend backend;
    ScreenshotService ss(&cfg, &backend);
    const QImage syntheticFrame = makeArtwork(1280, 720, QColor("#203a43"), QColor("#0f2027"), QStringLiteral("VALORANT"));
    ss.setFrameProvider([&]() { return syntheticFrame; });

    const auto pngRes = ss.captureFullscreen();
    QVERIFY(pngRes.ok);
    QCOMPARE(pngRes.width, 1280);
    QCOMPARE(pngRes.height, 720);
    QCOMPARE(pngRes.format, QStringLiteral("png"));
    QVERIFY(pngRes.filePath.contains(QStringLiteral("VALORANT-Win64-Shipping")));
    QCOMPARE(QFileInfo(pngRes.filePath).dir().dirName(), QStringLiteral("Screenshots"));
    QVERIFY(QFileInfo::exists(pngRes.filePath));
    QCOMPARE(QImage(pngRes.filePath).size(), QSize(1280, 720));
    QVERIFY(!QGuiApplication::clipboard()->image().isNull());

    QVERIFY(cfg.setValue(QStringLiteral("screenshot"), QStringLiteral("format"), QStringLiteral("webp")));
    const auto webpRes = ss.captureRegion(QRect(100, 120, 320, 180));
    QVERIFY(webpRes.ok);
    QCOMPARE(webpRes.format, QStringLiteral("webp"));
    QCOMPARE(webpRes.width, 320);
    QCOMPARE(webpRes.height, 180);
    QCOMPARE(QFileInfo(webpRes.filePath).dir().dirName(), QStringLiteral("Screenshots"));
    QCOMPARE(QImage(webpRes.filePath).size(), QSize(320, 180));

    QVERIFY(cfg.setValue(QStringLiteral("screenshot"), QStringLiteral("format"), QStringLiteral("jpg")));
    const auto jpgRes = ss.captureFullscreen();
    QVERIFY(jpgRes.ok);
    QCOMPARE(jpgRes.format, QStringLiteral("jpg"));
    QCOMPARE(QFileInfo(jpgRes.filePath).dir().dirName(), QStringLiteral("Screenshots"));
    QVERIFY(QFileInfo::exists(jpgRes.filePath));
}

void TestLibrary::testLibraryModelFilterSearchMultiSelectDelete()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("lib.db"))));
    Thumbnailer thumbnailer(tempDir.filePath(QStringLiteral("thumbs")));
    LibraryModel model(&db, &thumbnailer);

    const QString f1 = tempDir.filePath(QStringLiteral("a.png"));
    const QString f2 = tempDir.filePath(QStringLiteral("b.mp4"));
    QVERIFY(makeArtwork(640, 360, QColor("#111"), QColor("#333")).save(f1, "PNG"));
    QFile mp4(f2);
    QVERIFY(mp4.open(QIODevice::WriteOnly));
    mp4.write("stub");
    mp4.close();

    MediaItem m1;
    m1.filePath = f1;
    m1.fileName = QStringLiteral("a.png");
    m1.mediaType = QStringLiteral("screenshot");
    m1.gameName = QStringLiteral("Apex");
    m1.createdAtMs = 1000;
    m1.fileSizeBytes = 1024;
    const qint64 id1 = db.upsertMedia(m1);

    MediaItem m2;
    m2.filePath = f2;
    m2.fileName = QStringLiteral("b.mp4");
    m2.mediaType = QStringLiteral("clip");
    m2.gameName = QStringLiteral("Valorant");
    m2.createdAtMs = 2000;
    m2.fileSizeBytes = 4096;
    const qint64 id2 = db.upsertMedia(m2);

    model.reload();
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.totalCount(), 2);

    model.setTypeFilter(QStringLiteral("screenshot"));
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.data(model.index(0), LibraryModel::MediaIdRole).toLongLong(), id1);

    model.setTypeFilter(QStringLiteral("all"));
    model.setSearchQuery(QStringLiteral("Valorant"));
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.data(model.index(0), LibraryModel::MediaIdRole).toLongLong(), id2);

    model.setSearchQuery(QString());
    model.toggleSelection(id1);
    QCOMPARE(model.selectedCount(), 1);
    QVERIFY(model.hasSelection());

    model.selectAll();
    QCOMPARE(model.selectedCount(), 2);

    const QString thumbPath = tempDir.filePath(QStringLiteral("thumbs/custom.webp"));
    QVERIFY(makeArtwork(320, 180, QColor("#224"), QColor("#448")).save(thumbPath, "WEBP"));
    QSignalSpy changedSpy(&model, &QAbstractItemModel::dataChanged);
    model.onThumbnailReady(id1, thumbPath);
    QVERIFY(changedSpy.count() >= 1);
    QCOMPARE(model.selectedCount(), 2);

    QCOMPARE(model.deleteSelected(true), 2);
    QCOMPARE(model.totalCount(), 0);
    QVERIFY(!QFileInfo::exists(f1));
    QVERIFY(!QFileInfo::exists(f2));
}

void TestLibrary::testAppCoreEndToEndAndUiPreview()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    auto backend = std::make_shared<MockGameBackend>();
    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Test_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.databasePath = tempDir.filePath(QStringLiteral("library.db"));
    opts.thumbnailCacheDir = tempDir.filePath(QStringLiteral("thumbnails"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    opts.watchdogIntervalMs = 5000;
    opts.customBackend = backend;

    AppCore core(opts);
    QVERIFY(core.initialize());
    core.configManager()->setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), tempDir.filePath(QStringLiteral("Captures")));

    core.screenshotService()->setFrameProvider([]() {
        return makeArtwork(1920, 1080, QColor("#12263a"), QColor("#07080a"), QStringLiteral("VALORANT"));
    });

    core.hotkeyManager()->triggerAction(HotkeyManager::HotkeyAction::CaptureFullscreen);
    QCOMPARE(core.database()->totalCount(), 1);
    QCOMPARE(core.libraryModel()->count(), 1);

    core.thumbnailer()->waitForDone();
    QCoreApplication::processEvents();

    if (qEnvironmentVariableIsSet("FRAGMAN_PREVIEW_DIR")) {
        const QString previewDir = qEnvironmentVariable("FRAGMAN_PREVIEW_DIR");
        const QString capRoot = tempDir.filePath(QStringLiteral("Captures"));
        QDir().mkpath(capRoot);

        struct SeedSpec {
            QString game;
            QString file;
            QString type;
            qint64 ageMs;
            qint64 durationMs;
            qint64 sizeBytes;
            bool fav;
            QColor c1;
            QColor c2;
        };
        const QList<SeedSpec> seeds{
            {QStringLiteral("VALORANT"), QStringLiteral("VALORANT_clutch_23-10.mp4"), QStringLiteral("clip"), 60000, 42000, 38LL * 1024 * 1024, true, QColor("#4a1825"), QColor("#150b12")},
            {QStringLiteral("Counter-Strike 2"), QStringLiteral("CS2_mirage_ace.mp4"), QStringLiteral("clip"), 180000, 58000, 52LL * 1024 * 1024, false, QColor("#382b12"), QColor("#12100a")},
            {QStringLiteral("Elden Ring"), QStringLiteral("EldenRing_boss_arena.png"), QStringLiteral("screenshot"), 300000, 0, 3200LL * 1024, true, QColor("#2a2210"), QColor("#0d0c08")},
            {QStringLiteral("Cyberpunk 2077"), QStringLiteral("CP2077_nightcity_run.mp4"), QStringLiteral("recording"), 420000, 184000, 146LL * 1024 * 1024, false, QColor("#103542"), QColor("#0a141d")},
            {QStringLiteral("Apex Legends"), QStringLiteral("Apex_squad_wipe.mp4"), QStringLiteral("clip"), 600000, 30000, 27LL * 1024 * 1024, false, QColor("#3b1a14"), QColor("#120908")},
        };

        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (int i = 0; i < seeds.size(); ++i) {
            const auto& s = seeds.at(i);
            const QString dir = QDir(capRoot).filePath(s.game);
            QDir().mkpath(dir);
            const QString filePath = QDir(dir).filePath(s.file);
            QFile f(filePath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("preview-stub");
            f.close();

            MediaItem item;
            item.filePath = filePath;
            item.fileName = s.file;
            item.mediaType = s.type;
            item.gameName = s.game;
            item.createdAtMs = now - s.ageMs;
            item.durationMs = s.durationMs;
            item.fileSizeBytes = s.sizeBytes;
            item.width = 1920;
            item.height = 1080;
            item.favorite = s.fav;
            const qint64 id = core.database()->upsertMedia(item);
            const QString thumbPath = core.thumbnailer()->thumbnailPathFor(id);
            QVERIFY(makeArtwork(320, 180, s.c1, s.c2, s.game).save(thumbPath, "WEBP", 85));
            QVERIFY(core.database()->updateThumbnailPath(id, thumbPath));
        }
        core.libraryModel()->reload();

        core.openWindow();
        QVERIFY(core.isWindowOpen());
        core.mainWindow()->setProperty("activeTab", 0);
        QCoreApplication::processEvents();
        QTest::qWait(150);
        const QImage libSnap = core.mainWindow()->grabWindow();
        QVERIFY(!libSnap.isNull());
        QVERIFY(libSnap.save(previewDir + QStringLiteral("/library_view.png")));

        QVERIFY(QMetaObject::invokeMethod(core.mainWindow(), "openCommandPalette"));
        QCoreApplication::processEvents();
        QTest::qWait(100);
        const QImage paletteSnap = core.mainWindow()->grabWindow();
        QVERIFY(!paletteSnap.isNull());
        QVERIFY(paletteSnap.save(previewDir + QStringLiteral("/command_palette.png")));
    } else {
        core.openWindow();
        QVERIFY(core.isWindowOpen());
    }

    QPointer<QQmlApplicationEngine> enginePtr(core.qmlEngine());
    QPointer<QQuickWindow> windowPtr(core.mainWindow());
    core.requestUiTeardown();
    QTRY_VERIFY_WITH_TIMEOUT(enginePtr.isNull() && windowPtr.isNull(), 3000);
    QVERIFY(!core.isWindowOpen());
}

void TestLibrary::testRescanKeepsMetadataAndPruneSparesDetachedDrives()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString root = tempDir.filePath(QStringLiteral("media"));
    QVERIFY(QDir().mkpath(root));
    const auto writeFile = [](const QString& path, int bytes) {
        QFile f(path);
        return f.open(QIODevice::WriteOnly) && f.write(QByteArray(bytes, 'x')) == bytes;
    };

    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("catalog.db"))));

    MediaItem item;
    item.filePath = QFileInfo(root).absoluteFilePath() + QStringLiteral("/renamed.mp4");
    item.fileName = QStringLiteral("renamed.mp4");
    item.mediaType = QStringLiteral("recording");
    item.gameName = QStringLiteral("Portal 2");
    item.createdAtMs = 1234;
    item.fileSizeBytes = 10;
    item.favorite = true;
    QVERIFY(writeFile(item.filePath, 64));
    const qint64 id = db.upsertMedia(item);
    QVERIFY(id > 0);
    QVERIFY(writeFile(root + QStringLiteral("/anim.gif"), 32));

    QCOMPARE(db.scanDirectory(root, true), 2);
    const auto rescanned = db.getById(id);
    QVERIFY(rescanned.has_value());
    QCOMPARE(rescanned->fileSizeBytes, qint64(64));
    QCOMPARE(rescanned->mediaType, QStringLiteral("recording"));
    QCOMPARE(rescanned->gameName, QStringLiteral("Portal 2"));
    QCOMPARE(rescanned->createdAtMs, qint64(1234));
    QVERIFY(rescanned->favorite);
    QVERIFY(db.getByPath(QFileInfo(root + QStringLiteral("/anim.gif")).absoluteFilePath()).has_value());
    QCOMPARE(db.scanDirectory(root, true), 0);

#ifdef __linux__
    MediaItem detached = item;
    detached.filePath = QStringLiteral("/run/media/fragman-test-user/NoSuchDrive/fav.mp4");
    const qint64 detachedId = db.upsertMedia(detached);
    QVERIFY(detachedId > 0);
#endif
    QVERIFY(QFile::remove(item.filePath));
    QCOMPARE(db.pruneMissingFiles(), 1);
    QVERIFY(!db.getById(id).has_value());
#ifdef __linux__
    QVERIFY(db.getById(detachedId).has_value());
#endif
}

void TestLibrary::testLibraryReloadIsIncremental()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("catalog.db"))));
    const auto add = [&](int n, const QString& type) {
        MediaItem m;
        m.fileName = QStringLiteral("m%1.mp4").arg(n);
        m.filePath = tempDir.filePath(m.fileName);
        m.mediaType = type;
        m.createdAtMs = n * 1000;
        return db.upsertMedia(m);
    };
    const qint64 first = add(1, QStringLiteral("clip"));
    add(2, QStringLiteral("clip"));

    LibraryModel model(&db);
    model.reload();
    QCOMPARE(model.count(), 2);

    QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
    QSignalSpy inserts(&model, &QAbstractItemModel::rowsInserted);
    QSignalSpy removes(&model, &QAbstractItemModel::rowsRemoved);
    add(3, QStringLiteral("clip"));
    model.reload();
    QCOMPARE(model.count(), 3);
    QCOMPARE(inserts.count(), 1);
    QCOMPARE(inserts.at(0).at(1).toInt(), 0);
    QVERIFY(db.deleteMedia(first));
    model.reload();
    QCOMPARE(model.count(), 2);
    QCOMPARE(removes.count(), 1);
    QCOMPARE(resets.count(), 0);

    const qint64 hidden = add(4, QStringLiteral("recording"));
    model.setTypeFilter(QStringLiteral("clip"));
    model.toggleFavorite(hidden);
    QVERIFY(db.getById(hidden)->favorite);
}

void TestLibrary::testChildEnvironmentStripsAppImagePaths()
{
#ifdef __linux__
    const QByteArray prevLib = qgetenv("LD_LIBRARY_PATH");
    const bool hadLib = qEnvironmentVariableIsSet("LD_LIBRARY_PATH");
    qputenv("APPDIR", "/tmp/.mount_Fake");
    qputenv("LD_LIBRARY_PATH", "/tmp/.mount_Fake/usr/lib:/opt/keep");
    qputenv("QT_PLUGIN_PATH", "/tmp/.mount_Fake/usr/plugins");
    const QString key = QStringLiteral("LD_LIBRARY_PATH");
    const auto host = Thumbnailer::childEnvironment(QStringLiteral("/usr/bin/ffmpeg"));
    const auto bundled = Thumbnailer::childEnvironment(QStringLiteral("/tmp/.mount_Fake/usr/bin/ffmpeg"));
    qunsetenv("APPDIR");
    qunsetenv("QT_PLUGIN_PATH");
    if (hadLib) {
        qputenv("LD_LIBRARY_PATH", prevLib);
    } else {
        qunsetenv("LD_LIBRARY_PATH");
    }
    QCOMPARE(host.value(key), QStringLiteral("/opt/keep"));
    QVERIFY(!host.contains(QStringLiteral("QT_PLUGIN_PATH")));
    QCOMPARE(bundled.value(key), QStringLiteral("/tmp/.mount_Fake/usr/lib:/opt/keep"));
#else
    QSKIP("AppImage only");
#endif
}

void TestLibrary::testGameNames()
{
    QCOMPARE(game_names::fromProcess(QStringLiteral("LeagueClientUx")), QStringLiteral("League of Legends"));
    QVERIFY(game_names::isLobby(QStringLiteral("LeagueClientUx.exe")));
    QVERIFY(!game_names::isLobby(QStringLiteral("League of Legends.exe")));
    QCOMPARE(game_names::fromProcess(QStringLiteral("VALORANT-Win64-Shipping.exe")), QStringLiteral("VALORANT"));
    QCOMPARE(game_names::fromProcess(QStringLiteral("steamwebhelper")), QString());
    QCOMPARE(game_names::fromProcess(QStringLiteral("Fragman")), QString());
}

void TestLibrary::testTitlesAndDates()
{
    MediaItem item;
    item.createdAtMs = QDateTime(QDate(2020, 12, 17), QTime(14, 7)).toMSecsSinceEpoch();
    media_text::setLanguage(QStringLiteral("tr_TR"));
    QCOMPARE(media_text::title(item), QStringLiteral("17 Aralık 2020, 14:07"));
    QCOMPARE(media_text::subtitle(item), QString());
    item.gameName = QStringLiteral("VALORANT");
    QCOMPARE(media_text::title(item), QStringLiteral("17 Aralık 2020, 14:07"));
    QCOMPARE(media_text::subtitle(item), QStringLiteral("VALORANT"));
    item.title = QStringLiteral("Son raund");
    QCOMPARE(media_text::title(item), QStringLiteral("Son raund"));
    QVERIFY(media_text::matches(item, QStringLiteral("aralik")));
    QVERIFY(media_text::matches(item, QStringLiteral("valorant")));
    QVERIFY(media_text::matches(item, QStringLiteral("SON")));
    QVERIFY(!media_text::matches(item, QStringLiteral("ocak")));
    media_text::setLanguage(QStringLiteral("en_US"));
    QCOMPARE(media_text::subtitle(item), QStringLiteral("VALORANT · December 17, 2020, 14:07"));

    MediaItem shot;
    shot.mediaType = QStringLiteral("screenshot");
    shot.fileName = QStringLiteral("firefox_2026-12-23_15-46-25-599.png");
    QCOMPARE(media_text::source(shot), QStringLiteral("Firefox"));
    shot.fileName = QStringLiteral("Fragman_2026-12-23_15-46-25-599.png");
    QCOMPARE(media_text::source(shot), QString());
    shot.fileName = QStringLiteral("holiday.png");
    QCOMPARE(media_text::source(shot), QString());
}

void TestLibrary::testOldLibraryGameNamesAreCleaned()
{
    QTemporaryDir tempDir;
    const QString path = tempDir.filePath(QStringLiteral("old.db"));
    const auto item = [](const QString& name, const QString& game) {
        MediaItem out;
        out.filePath = QStringLiteral("Z:/none/") + name;
        out.fileName = name;
        out.mediaType = QStringLiteral("clip");
        out.gameName = game;
        out.createdAtMs = 1700000000000LL;
        return out;
    };
    qint64 own = 0;
    qint64 league = 0;
    qint64 savedReplay = 0;
    {
        Database db;
        QVERIFY(db.open(path));
        own = db.upsertMedia(item(QStringLiteral("Fragman_1.mp4"), QStringLiteral("Fragman")));
        league = db.upsertMedia(item(QStringLiteral("b.mp4"), QStringLiteral("LeagueClientUx")));
        QVERIFY(own > 0 && league > 0);
        MediaItem replay = item(QStringLiteral("Fragman_2026-12-25_07-02-38.mp4"), QString());
        replay.mediaType = QStringLiteral("recording");
        savedReplay = db.upsertMedia(replay);
    }
    sqlite3* raw = nullptr;
    QCOMPARE(sqlite3_open(path.toUtf8().constData(), &raw), SQLITE_OK);
    QCOMPARE(sqlite3_exec(raw, "ALTER TABLE media_items DROP COLUMN title; PRAGMA user_version = 0;", nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(raw);

    Database db;
    QVERIFY(db.open(path));
    QCOMPARE(db.getById(savedReplay)->mediaType, QStringLiteral("clip"));
    QCOMPARE(db.getById(own)->gameName, QString());
    QCOMPARE(db.getById(league)->gameName, QStringLiteral("League of Legends"));
    QVERIFY(db.setTitle(own, QStringLiteral("Benim klibim")));
    QCOMPARE(db.getById(own)->title, QStringLiteral("Benim klibim"));

    QVERIFY(!db.setGameOfFile(QStringLiteral("C:/nowhere.mp4"), QStringLiteral("VALORANT")));
    QVERIFY(db.setGameOfFile(db.getById(savedReplay)->filePath, QStringLiteral("VALORANT")));
    QCOMPARE(db.getById(savedReplay)->gameName, QStringLiteral("VALORANT"));
    QCOMPARE(db.setGame({own, 999999}, QStringLiteral(" VALORANT ")), 1);
    QCOMPARE(db.assignAudioPrograms(1500000000000LL, 1500000000001LL, QStringLiteral("{}")), 0);
    QVERIFY(db.assignAudioPrograms(1600000000000LL, 4000000000000LL, QStringLiteral("{\"Chat Audio\":[\"Discord\"]}")) >= 1);
    QCOMPARE(db.getById(own)->gameName, QStringLiteral("VALORANT"));
    QCOMPARE(db.getById(league)->gameName, QStringLiteral("League of Legends"));
}

void TestLibrary::testSessions()
{
    QTemporaryDir tempDir;
    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("sessions.db"))));
    const qint64 noon = QDateTime(QDate(2026, 3, 4), QTime(12, 0)).toMSecsSinceEpoch();
    const qint64 minute = 60000;
    const auto add = [&db](const QString& path, const QString& type, qint64 when, const QString& game) {
        MediaItem out;
        out.filePath = path;
        out.fileName = QFileInfo(path).fileName();
        out.mediaType = type;
        out.gameName = game;
        out.createdAtMs = when;
        return db.upsertMedia(out);
    };
    const QString valorant = QStringLiteral("VALORANT");
    const QString clip = QStringLiteral("clip");
    const qint64 older = add(QStringLiteral("Z:/c/a.mp4"), clip, noon - 91 * minute, valorant);
    const qint64 first = add(QStringLiteral("Z:/c/b.mp4"), clip, noon, QStringLiteral("Elden Ring"));
    const qint64 second = add(QStringLiteral("Z:/c/c.mp4"), clip, noon + 90 * minute, valorant);
    const qint64 third = add(QStringLiteral("Z:/c/d.mp4"), clip, noon + 100 * minute, valorant);
    add(QStringLiteral("Z:/c/Exports/e.mp4"), clip, noon + 300 * minute, valorant);
    const qint64 oldShot = add(QStringLiteral("Z:/c/s.png"), QStringLiteral("screenshot"), noon - minute, valorant);
    const qint64 newShot = add(QStringLiteral("Z:/c/t.png"), QStringLiteral("screenshot"), noon + 400 * minute, valorant);

    LibraryModel library(&db);
    QVERIFY(library.sessions(5).isEmpty());
    library.reload();

    const QVariantList sessions = library.sessions(5);
    QCOMPARE(sessions.size(), 2);
    const QVariantMap latest = sessions.at(0).toMap();
    QCOMPARE(latest.value(QStringLiteral("clips")).toList(), (QVariantList{third, second, first}));
    QCOMPARE(latest.value(QStringLiteral("game")).toString(), valorant);
    QCOMPARE(latest.value(QStringLiteral("time")).toString(), QStringLiteral("12:00–13:40"));
    QCOMPARE(sessions.at(1).toMap().value(QStringLiteral("clips")).toList(), (QVariantList{older}));
    QCOMPARE(sessions.at(1).toMap().value(QStringLiteral("time")).toString(), QStringLiteral("10:29"));
    QCOMPARE(library.sessions(1).size(), 1);

    QCOMPARE(library.latestScreenshots(5), (QList<qint64>{newShot, oldShot}));
    QCOMPARE(library.latestScreenshots(1), (QList<qint64>{newShot}));
}

void TestLibrary::testSectionsSourcesAndFollowers()
{
    QTemporaryDir tempDir;
    Database db;
    QVERIFY(db.open(tempDir.filePath(QStringLiteral("filters.db"))));
    const qint64 now = QDateTime(QDate::currentDate(), QTime(12, 0)).toMSecsSinceEpoch();
    const qint64 day = 86400000LL;
    const auto add = [&db](const QString& path, const QString& type, qint64 when, bool favorite) {
        MediaItem out;
        out.filePath = path;
        out.fileName = QFileInfo(path).fileName();
        out.mediaType = type;
        out.gameName = QStringLiteral("VALORANT");
        out.createdAtMs = when;
        const qint64 id = db.upsertMedia(out);
        if (favorite) {
            db.setFavorite(id, true);
        }
        return id;
    };
    add(QStringLiteral("Z:/c/a.mp4"), QStringLiteral("clip"), now, false);
    add(QStringLiteral("Z:/c/b.mp4"), QStringLiteral("clip"), now - 1000, true);
    const qint64 cut = add(QStringLiteral("Z:/c/Exports/c.mp4"), QStringLiteral("clip"), now - day, false);
    add(QStringLiteral("Z:/c/s.png"), QStringLiteral("screenshot"), now, true);

    LibraryModel library(&db);
    LibraryModel model(&db);
    model.setTypeFilter(QStringLiteral("video"));
    model.follow(&library);
    library.reload();
    QCOMPARE(model.count(), 3);
    QCOMPARE(model.sectionCounts().value(QStringLiteral("favorites")).toInt(), 1);
    QCOMPARE(model.sectionCounts().value(QStringLiteral("trimmed")).toInt(), 1);
    QCOMPARE(model.sources().size(), 1);
    QCOMPARE(model.sources().at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("VALORANT"));

    model.setSection(QStringLiteral("favorites"));
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.sectionCounts().value(QStringLiteral("all")).toInt(), 3);
    model.setSection(QStringLiteral("trimmed"));
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.idAt(0), cut);
    model.setSection(QStringLiteral("all"));
    model.setSource(QString());
    QCOMPARE(model.source(), QString(LibraryModel::kAnySource));
    QCOMPARE(model.count(), 3);

    QCOMPARE(model.aspectRatios().size(), 3);
    QVERIFY(model.itemAt(0).value(QStringLiteral("title")).toString().endsWith(QStringLiteral(", 12:00")));
    QVERIFY(model.itemAt(3).isEmpty());

    // Changes made through one list reach the others, and a change is announced once per batch.
    QTRY_VERIFY(model.revision() > 0);
    QCoreApplication::processEvents();
    const int revision = model.revision();
    QSignalSpy selection(&model, &LibraryModel::selectionChanged);
    model.toggleSelection(cut);
    QVERIFY(model.itemAt(2).value(QStringLiteral("selected")).toBool());
    QVERIFY(model.deleteItem(cut, false));
    QCOMPARE(model.count(), 2);
    QCOMPARE(library.count(), 3);
    QVERIFY(!model.hasSelection());
    QVERIFY(selection.count() >= 2);
    QTRY_COMPARE(model.revision(), revision + 1);

    // New pictures leave the layout alone, another shape does not.
    const int layout = model.layoutRevision();
    const int before = model.revision();
    const qint64 kept = model.idAt(0);
    model.onThumbnailReady(kept, QStringLiteral("Z:/thumbs/c.webp"));
    QTRY_COMPARE(model.revision(), before + 1);
    QCOMPARE(model.layoutRevision(), layout);
    model.onVideoInfoReady(kept, 5000, 1920, 1080);
    QTRY_COMPARE(model.layoutRevision(), layout + 1);
}

void TestLibrary::testScanRunsInTheBackground()
{
    QTemporaryDir dir;
    const QString captures = dir.filePath(QStringLiteral("Captures"));
    QVERIFY(QDir().mkpath(captures));
    const auto write = [&captures](const char* name) {
        QFile out(QDir(captures).filePath(QString::fromLatin1(name)));
        return out.open(QIODevice::WriteOnly) && out.write("clip") > 0;
    };
    QVERIFY(write("VALORANT_2026-01-02_10-00-00.mp4"));
    {
        ConfigManager config(dir.filePath(QStringLiteral("config.json")));
        config.setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), captures);
        config.save();
    }

    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Test_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = dir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = dir.filePath(QStringLiteral("app.log"));
    opts.databasePath = dir.filePath(QStringLiteral("library.db"));
    opts.thumbnailCacheDir = dir.filePath(QStringLiteral("thumbs"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = true;
    opts.customBackend = std::make_shared<MockGameBackend>();
    AppCore core(opts);
    QVERIFY(core.initialize());
    QTRY_COMPARE(core.libraryModel()->count(), 1);

    // One that is asked for during another still finds what was added in between.
    core.rescanLibrary();
    QVERIFY(write("VALORANT_2026-01-02_10-00-01.mp4"));
    core.rescanLibrary();
    QTRY_COMPARE(core.libraryModel()->count(), 2);
    // Closing right after the start of a scan waits for it.
    core.rescanLibrary();
}

void TestLibrary::testBackdropIsSmallAndOpaque()
{
    const QImage blurred = BackdropProvider::blurred(makeArtwork(1920, 1080, Qt::red, Qt::blue));
    QCOMPARE(blurred.size(), QSize(192, 108));
    QCOMPARE(qAlpha(blurred.pixel(0, 0)), 255);
    const QImage stripe = BackdropProvider::blurred(makeArtwork(2, 20000, Qt::red, Qt::blue));
    QVERIFY(!stripe.isNull());
    QVERIFY(stripe.height() <= 1000);
}

QTEST_MAIN(TestLibrary)
#include "test_library.moc"
