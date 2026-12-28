#include "core/UpdatePackage.h"
#include "core/Updater.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include <monocypher-ed25519.h>

#ifndef _WIN32
#include <sys/stat.h>
#endif

using namespace fragman;

namespace {

void write(const QString& path, const QByteArray& data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(data), data.size());
}

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

struct Key {
    QByteArray secret = QByteArray(64, 0);
    QByteArray open = QByteArray(32, 0);

    explicit Key(char fill)
    {
        QByteArray seed(32, fill);
        crypto_ed25519_key_pair(reinterpret_cast<uint8_t*>(secret.data()), reinterpret_cast<uint8_t*>(open.data()),
                                reinterpret_cast<uint8_t*>(seed.data()));
    }

    QByteArray sign(const QByteArray& data) const
    {
        QByteArray signature(64, 0);
        crypto_ed25519_sign(reinterpret_cast<uint8_t*>(signature.data()),
                            reinterpret_cast<const uint8_t*>(secret.constData()),
                            reinterpret_cast<const uint8_t*>(data.constData()), static_cast<size_t>(data.size()));
        return signature.toBase64() + '\n';
    }
};

// Serves files like GitHub does: a redirect first, then ranges.
class ReleaseServer : public QTcpServer {
public:
    QHash<QString, QByteArray> files;
    qint64 servedBytes = 0;
    bool ignoreRanges = false;

    ReleaseServer()
    {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket* socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
                    const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                    socket->setProperty("request", request);
                    if (request.endsWith("\r\n\r\n")) {
                        socket->setProperty("request", QByteArray());
                        respond(socket, request);
                    }
                });
            }
        });
    }

    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }

private:
    void respond(QTcpSocket* socket, const QByteArray& request)
    {
        const QString path = QString::fromLatin1(request.split(' ').value(1));
        if (!path.startsWith(QStringLiteral("/cdn"))) {
            socket->write("HTTP/1.1 302 Found\r\nLocation: " + (url() + "/cdn" + path).toLatin1() +
                          "\r\nContent-Length: 0\r\n\r\n");
            return;
        }
        if (!files.contains(path.mid(4))) {
            socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
            return;
        }
        QByteArray body = files.value(path.mid(4));
        QByteArray status = "200 OK";
        static const QRegularExpression range(QStringLiteral("range: bytes=(\\d+)-(\\d+)"),
                                              QRegularExpression::CaseInsensitiveOption);
        const auto match = range.match(QString::fromLatin1(request));
        if (match.hasMatch() && !ignoreRanges) {
            const qint64 first = match.captured(1).toLongLong();
            body = body.mid(first, match.captured(2).toLongLong() - first + 1);
            status = "206 Partial Content";
            servedBytes += body.size();
        }
        socket->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
    }
};

}

class TestUpdate : public QObject {
    Q_OBJECT

private slots:
    void init();
    void testVersionsAndPaths();
    void testRejectsBadManifests();
    void testDownloadsOnlyChangedFiles();
    void testAppliesAndCleansUp();
    void testRollsBack();
    void testResumesAfterInterruption();
    void testDamagedDownload();
    void testServerWithoutRanges();
    void testDamagedStagingIsNotApplied();
    void testNoUpdate();
    void testImageUpdate();
    void testImageResumes();
    void testDamagedImage();
    void testPackageOnlyNotifies();
    void testSignatures();
    void testUnsignedIsRefused();
    void testWithoutKeyOnlyNotifies();
    void testTamperedStagingIsNotApplied();
    void testForeignStagingIsIgnored();
    void testBrokenChunksStayInBounds();

private:
    QString app(const QString& path) const { return m_dir->filePath(QStringLiteral("app/") + path); }
    QString appDir() const { return m_dir->filePath(QStringLiteral("app")); }
    void verifyOldVersion() const;
    QString runCheck();
    QString runCheck(const Updater::Installation& installation);
    void prepareImages();
    void sign(const QString& name);
    update::Installed files() const { return {appDir(), {}, m_key.open}; }
    update::Installed image() const { return {m_image.dir, QFileInfo(m_image.image).fileName(), m_key.open}; }

    Key m_key{'k'};
    QByteArray m_publicKey;
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<ReleaseServer> m_server;
    QByteArray m_library;
    QByteArray m_oldImage;
    QByteArray m_newImage;
    Updater::Installation m_image;
};

void TestUpdate::sign(const QString& name)
{
    m_server->files.insert(QStringLiteral("/download/v1.1.0/%1.sig").arg(name),
                           m_key.sign(m_server->files.value(QStringLiteral("/latest/download/") + name)));
}

void TestUpdate::init()
{
    m_publicKey = m_key.open;
    m_dir = std::make_unique<QTemporaryDir>();
    m_library = QByteArray(200000, 'q');

    write(app(QStringLiteral("Fragman.exe")), "old exe");
    write(app(QStringLiteral("library.dll")), m_library);
    write(app(QStringLiteral("qml/Gone.qml")), "gone");
    write(app(QStringLiteral("unins000.exe")), "uninstaller");
    write(app(QStringLiteral("notes.txt")), "user file");
    write(app(QStringLiteral("files.txt")), "Fragman.exe\nfiles.txt\nlibrary.dll\nqml/Gone.qml\n../outside.txt\n");
    write(m_dir->filePath(QStringLiteral("outside.txt")), "outside");

    const QString release = m_dir->filePath(QStringLiteral("release"));
    write(release + QStringLiteral("/Fragman.exe"), "new exe");
    write(release + QStringLiteral("/library.dll"), m_library);
    write(release + QStringLiteral("/qml/New.qml"), "new qml");

    QString error;
    const QString pack = m_dir->filePath(QStringLiteral("update.pack"));
    const QString manifest = m_dir->filePath(QStringLiteral("update.json"));
    QVERIFY2(update::createPackage(release, QStringLiteral("1.1.0"), pack, manifest, &error), qPrintable(error));

    m_server = std::make_unique<ReleaseServer>();
    QVERIFY(m_server->listen(QHostAddress::LocalHost));
    m_server->files.insert(QStringLiteral("/latest/download/update-windows-x64.json"), read(manifest));
    m_server->files.insert(QStringLiteral("/download/v1.1.0/update-windows-x64.pack"), read(pack));
    sign(QStringLiteral("update-windows-x64.json"));
}

void TestUpdate::verifyOldVersion() const
{
    QCOMPARE(read(app(QStringLiteral("Fragman.exe"))), QByteArray("old exe"));
    QCOMPARE(read(app(QStringLiteral("library.dll"))), m_library);
    QCOMPARE(read(app(QStringLiteral("qml/Gone.qml"))), QByteArray("gone"));
    QVERIFY(!QFile::exists(app(QStringLiteral("qml/New.qml"))));
}

QString TestUpdate::runCheck()
{
    return runCheck({Updater::Installation::Kind::Files, appDir(), {}});
}

QString TestUpdate::runCheck(const Updater::Installation& installation)
{
    Updater::Options options;
    options.installation = installation;
    options.currentVersion = QStringLiteral("1.0.0");
    options.releasesUrl = m_server->url();
    options.publicKey = m_publicKey;
    Updater updater(options);
    updater.check();
    const bool done = QTest::qWaitFor([&]() {
        return updater.state() != QStringLiteral("checking") && updater.state() != QStringLiteral("downloading");
    }, 10000);
    return done ? updater.state() : QStringLiteral("timeout");
}

void TestUpdate::testVersionsAndPaths()
{
    QVERIFY(update::isNewer(QStringLiteral("0.1.10"), QStringLiteral("0.1.9")));
    QVERIFY(!update::isNewer(QStringLiteral("0.1.3"), QStringLiteral("0.1.3")));
    QVERIFY(!update::isNewer(QString(), QStringLiteral("0.1.3")));

    QVERIFY(update::isSafePath(QStringLiteral("data/libobs/default.effect")));
    for (const char* path : {"", "/etc", "../a", "a/../b", "a//b", "C:/a", "a\\b", "unins000.exe", "a./b", "a ", ".bashrc",
                             ".ssh/authorized_keys"}) {
        QVERIFY2(!update::isSafePath(QString::fromLatin1(path)), path);
    }
    const QString staging = QFileInfo(update::stagingDir(QStringLiteral("/app"))).fileName();
    QVERIFY(!update::isSafePath(staging + QStringLiteral("/x")));
}

void TestUpdate::testRejectsBadManifests()
{
    const QByteArray valid = read(m_dir->filePath(QStringLiteral("update.json")));
    QVERIFY(update::Manifest::fromJson(valid));
    QVERIFY(!update::Manifest::fromJson("not json"));
    QVERIFY(!update::Manifest::fromJson("{\"version\":\"1.1.0\",\"files\":[]}"));
    QVERIFY(!update::Manifest::fromJson(QByteArray(valid).replace("1.1.0", "1.1.0/../x")));
    QVERIFY(!update::Manifest::fromJson(QByteArray(valid).replace("library.dll", "../library.dll")));
}

void TestUpdate::testDownloadsOnlyChangedFiles()
{
    QCOMPARE(runCheck(), QStringLiteral("ready"));
    const qint64 total = m_server->files.value(QStringLiteral("/download/v1.1.0/update-windows-x64.pack")).size();
    QVERIFY(m_server->servedBytes > 0);
    QVERIFY(m_server->servedBytes < total);
    QVERIFY(!QFile::exists(update::stagedFilePath(appDir(), QStringLiteral("library.dll"))));
    verifyOldVersion();

    const qint64 served = m_server->servedBytes;
    QCOMPARE(runCheck(), QStringLiteral("ready"));
    QCOMPARE(m_server->servedBytes, served);
}

void TestUpdate::testAppliesAndCleansUp()
{
    QCOMPARE(runCheck(), QStringLiteral("ready"));
    QVERIFY(update::apply(files(), QStringLiteral("1.0.0")));
    QCOMPARE(read(app(QStringLiteral("Fragman.exe"))), QByteArray("new exe"));
    QCOMPARE(read(app(QStringLiteral("qml/New.qml"))), QByteArray("new qml"));
    QVERIFY(!QFile::exists(app(QStringLiteral("qml/Gone.qml"))));
    QCOMPARE(read(app(QStringLiteral("notes.txt"))), QByteArray("user file"));
    QCOMPARE(read(app(QStringLiteral("unins000.exe"))), QByteArray("uninstaller"));
    QCOMPARE(read(m_dir->filePath(QStringLiteral("outside.txt"))), QByteArray("outside"));

    QVERIFY(!update::wasInterrupted(appDir(), QStringLiteral("1.1.0")));
    update::cleanUp(appDir());
    QVERIFY(QFile::exists(update::stagingDir(appDir())));
    update::confirm(appDir(), QStringLiteral("1.1.0"));
    QVERIFY(update::isConfirmed(appDir()));
    update::cleanUp(appDir());
    QVERIFY(!QFile::exists(update::stagingDir(appDir())));
}

void TestUpdate::testRollsBack()
{
    QCOMPARE(runCheck(), QStringLiteral("ready"));
    QVERIFY(update::apply(files(), QStringLiteral("1.0.0")));
    QVERIFY(update::rollback(files(), true));
    verifyOldVersion();
    QCOMPARE(update::failedVersion(appDir()), QStringLiteral("1.1.0"));
    QCOMPARE(runCheck(), QStringLiteral("current"));
}

void TestUpdate::testResumesAfterInterruption()
{
    QCOMPARE(runCheck(), QStringLiteral("ready"));
    QVERIFY(update::apply(files(), QStringLiteral("1.0.0")));
    QVERIFY(update::wasInterrupted(appDir(), QStringLiteral("1.0.0")));
    QVERIFY(update::rollback(files(), false));
    verifyOldVersion();
    QVERIFY(!update::wasInterrupted(appDir(), QStringLiteral("1.0.0")));
    QCOMPARE(runCheck(), QStringLiteral("ready"));
}

void TestUpdate::testDamagedDownload()
{
    QByteArray& pack = m_server->files[QStringLiteral("/download/v1.1.0/update-windows-x64.pack")];
    pack.fill('x');
    QTest::ignoreMessage(QtWarningMsg, "Updater: a downloaded file is damaged");
    QCOMPARE(runCheck(), QStringLiteral("error"));
    QVERIFY(update::readyVersion(files(), QStringLiteral("1.0.0")).isEmpty());
    verifyOldVersion();
}

void TestUpdate::testServerWithoutRanges()
{
    m_server->ignoreRanges = true;
    QCOMPARE(runCheck(), QStringLiteral("error"));
    verifyOldVersion();
}

void TestUpdate::testDamagedStagingIsNotApplied()
{
    QCOMPARE(runCheck(), QStringLiteral("ready"));
    write(update::stagedFilePath(appDir(), QStringLiteral("Fragman.exe")), "tampered");
    QVERIFY(!update::apply(files(), QStringLiteral("1.0.0")));
    verifyOldVersion();
    QVERIFY(update::readyVersion(files(), QStringLiteral("1.0.0")).isEmpty());
}

void TestUpdate::testNoUpdate()
{
    QByteArray& manifest = m_server->files[QStringLiteral("/latest/download/update-windows-x64.json")];
    manifest.replace("1.1.0", "1.0.0");
    QCOMPARE(runCheck(), QStringLiteral("current"));
    QVERIFY(!QFile::exists(update::stagingDir(appDir())));
    m_server->files.clear();
    QCOMPARE(runCheck(), QStringLiteral("error"));
}

void TestUpdate::prepareImages()
{
    QRandomGenerator random(7);
    QByteArray data(4 * 1024 * 1024, Qt::Uninitialized);
    random.fillRange(reinterpret_cast<quint32*>(data.data()), data.size() / 4);
    m_oldImage = data;
    // Replaced bytes, plus an insertion that shifts everything after it.
    m_newImage = data.first(1000000) + QByteArray(50001, 'n') + data.sliced(1040000);

    const QString path = m_dir->filePath(QStringLiteral("images/My Fragman.AppImage"));
    write(path, m_oldImage);
    QVERIFY(QFile::setPermissions(path, QFile::permissions(path) | QFile::ExeOwner));
    write(m_dir->filePath(QStringLiteral("images/files.txt")), "holiday.jpg\n");
    write(m_dir->filePath(QStringLiteral("images/holiday.jpg")), "photo");
    m_image = {Updater::Installation::Kind::Image, m_dir->filePath(QStringLiteral("images")), path};

    const QString release = m_dir->filePath(QStringLiteral("release.AppImage"));
    const QString manifest = m_dir->filePath(QStringLiteral("image.json"));
    QString error;
    write(release, m_newImage);
    QVERIFY2(update::createImageManifest(release, QStringLiteral("1.1.0"), manifest, &error), qPrintable(error));
    m_server->files.insert(QStringLiteral("/latest/download/update-linux-x86_64.json"), read(manifest));
    m_server->files.insert(QStringLiteral("/download/v1.1.0/Fragman-x86_64.AppImage"), m_newImage);
    sign(QStringLiteral("update-linux-x86_64.json"));
}

void TestUpdate::testImageUpdate()
{
    prepareImages();
    QCOMPARE(runCheck(m_image), QStringLiteral("ready"));
    QVERIFY(m_server->servedBytes >= 50001);
    QVERIFY(m_server->servedBytes < m_newImage.size() / 4);
    QCOMPARE(read(m_image.image), m_oldImage);

    QVERIFY(update::apply(image(), QStringLiteral("1.0.0")));
    QCOMPARE(read(m_image.image), m_newImage);
#ifndef _WIN32
    QVERIFY(QFileInfo(m_image.image).isExecutable());
#endif
    // The directory belongs to the user, nothing else in it may change.
    QCOMPARE(read(m_dir->filePath(QStringLiteral("images/holiday.jpg"))), QByteArray("photo"));

    QVERIFY(update::rollback(image(), true));
    QCOMPARE(read(m_image.image), m_oldImage);
    QCOMPARE(runCheck(m_image), QStringLiteral("current"));
}

void TestUpdate::testImageResumes()
{
    prepareImages();
    const auto manifest = update::ImageManifest::fromJson(read(m_dir->filePath(QStringLiteral("image.json"))));
    QVERIFY(manifest);
    write(QDir(update::stagingDir(m_image.dir)).filePath(QStringLiteral("download.part")), m_newImage);
    QCOMPARE(runCheck(m_image), QStringLiteral("ready"));
    QCOMPARE(m_server->servedBytes, 0);
}

void TestUpdate::testDamagedImage()
{
    prepareImages();
    m_server->files[QStringLiteral("/download/v1.1.0/Fragman-x86_64.AppImage")].fill('x');
    QTest::ignoreMessage(QtWarningMsg, "Updater: a downloaded file is damaged");
    QCOMPARE(runCheck(m_image), QStringLiteral("error"));
    QVERIFY(update::readyVersion(image(), QStringLiteral("1.0.0")).isEmpty());
    QCOMPARE(read(m_image.image), m_oldImage);
}

void TestUpdate::testPackageOnlyNotifies()
{
    prepareImages();
    QCOMPARE(runCheck({Updater::Installation::Kind::Package, appDir(), {}}), QStringLiteral("available"));
    QVERIFY(!QFile::exists(update::stagingDir(appDir())));
    QCOMPARE(m_server->servedBytes, 0);
}

void TestUpdate::testSignatures()
{
    // The first test vector with a message from RFC 8032.
    const QByteArray key = QByteArray::fromHex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
    const QByteArray signature = QByteArray::fromHex(
        "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
        "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00").toBase64();
    QVERIFY(update::isSigned({"r", signature}, key));
    QVERIFY(!update::isSigned({"s", signature}, key));
    QVERIFY(!update::isSigned({"r", {}}, key));
    QVERIFY(!update::isSigned({"r", signature}, {}));
    QCOMPARE(update::decodeKey(key.toBase64() + '\n'), key);
    QVERIFY(update::decodeKey(QByteArray(32, 0).toBase64()).isEmpty());
    QVERIFY(update::decodeKey("short").isEmpty());
}

void TestUpdate::testUnsignedIsRefused()
{
    const QString name = QStringLiteral("update-windows-x64.json");
    QByteArray& signature = m_server->files[QStringLiteral("/download/v1.1.0/%1.sig").arg(name)];
    signature = Key('x').sign(m_server->files.value(QStringLiteral("/latest/download/") + name));
    QTest::ignoreMessage(QtWarningMsg, "Updater: the release manifest is not signed by the project");
    QCOMPARE(runCheck(), QStringLiteral("error"));
    m_server->files.remove(QStringLiteral("/download/v1.1.0/%1.sig").arg(name));
    QCOMPARE(runCheck(), QStringLiteral("error"));
    QCOMPARE(m_server->servedBytes, 0);
    QVERIFY(update::readyVersion(files(), QStringLiteral("1.0.0")).isEmpty());
    verifyOldVersion();
}

void TestUpdate::testWithoutKeyOnlyNotifies()
{
    if (!update::decodeKey(FRAGMAN_TEST_BUILD_KEY).isEmpty()) {
        QSKIP("This build has a key");
    }
    m_publicKey.clear();
    QCOMPARE(runCheck(), QStringLiteral("available"));
    QCOMPARE(m_server->servedBytes, 0);
}

void TestUpdate::testTamperedStagingIsNotApplied()
{
    prepareImages();
    QCOMPARE(runCheck(m_image), QStringLiteral("ready"));
    const QDir staging(update::stagingDir(m_image.dir));
    const QString evil = update::stagedFilePath(m_image.dir, image().image);
    write(evil, "evil");
    const QString manifest = staging.filePath(QStringLiteral("manifest.json"));
    const QByteArray original = read(manifest);
    write(manifest, QByteArray(original).replace(
        QJsonDocument::fromJson(original).object().value(QStringLiteral("sha256")).toString().toLatin1(),
        update::hashFile(evil)));
    QVERIFY(update::readyVersion(image(), QStringLiteral("1.0.0")).isEmpty());
    QVERIFY(!update::apply(image(), QStringLiteral("1.0.0")));
    QCOMPARE(read(m_image.image), m_oldImage);

    // Nothing but the image may be touched, whatever the journal says.
    write(staging.filePath(QStringLiteral("applied.json")), "{\"version\":\"1.1.0\",\"added\":[\"holiday.jpg\"]}");
    write(staging.filePath(QStringLiteral("old/holiday.jpg")), "other");
    update::rollback(image(), false);
    QCOMPARE(read(m_dir->filePath(QStringLiteral("images/holiday.jpg"))), QByteArray("photo"));
}

void TestUpdate::testForeignStagingIsIgnored()
{
#ifdef _WIN32
    QSKIP("Directories are protected by their location on Windows");
#else
    prepareImages();
    const QString staging = update::stagingDir(m_image.dir);
    const QString elsewhere = m_dir->filePath(QStringLiteral("elsewhere"));
    QVERIFY(QDir().mkpath(elsewhere));
    QVERIFY(QFile::link(elsewhere, staging));
    QCOMPARE(runCheck(m_image), QStringLiteral("available"));
    QVERIFY(QDir(elsewhere).isEmpty());
    QVERIFY(QFile::remove(staging));

    QCOMPARE(runCheck(m_image), QStringLiteral("ready"));
    const QByteArray path = QFile::encodeName(staging);
    struct stat info{};
    QCOMPARE(stat(path.constData(), &info), 0);
    QCOMPARE(info.st_mode & 0777, mode_t(0700));
    QCOMPARE(chmod(path.constData(), 0777), 0);
    QVERIFY(update::readyVersion(image(), QStringLiteral("1.0.0")).isEmpty());
    QCOMPARE(chmod(path.constData(), 0755), 0);
    QCOMPARE(update::readyVersion(image(), QStringLiteral("1.0.0")), QStringLiteral("1.1.0"));
#endif
}

void TestUpdate::testBrokenChunksStayInBounds()
{
    // Claims that a short chunk of the installed image is much longer.
    const QString source = m_dir->filePath(QStringLiteral("small.AppImage"));
    write(source, "tiny");
    update::ImageManifest manifest;
    manifest.version = QStringLiteral("1.1.0");
    manifest.size = 64 * 1024 * 1024;
    manifest.sha256 = QByteArray(64, 'a');
    manifest.chunks.append({0, manifest.size, update::hashFile(source)});
    std::atomic<bool> cancel{false};
    const QString target = m_dir->filePath(QStringLiteral("small.part"));
    const auto missing = update::assembleImage(source, target, manifest, cancel);
    QVERIFY(missing);
    QCOMPARE(missing->size(), 1);

    QVERIFY(QFile::remove(target));
    cancel = true;
    QVERIFY(!update::assembleImage(source, target, manifest, cancel));
    QCOMPARE(QFileInfo(target).size(), 0);
}

QTEST_GUILESS_MAIN(TestUpdate)
#include "test_update.moc"
