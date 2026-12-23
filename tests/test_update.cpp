#include "core/UpdatePackage.h"
#include "core/Updater.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

using namespace clipstudio;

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

private:
    QString app(const QString& path) const { return m_dir->filePath(QStringLiteral("app/") + path); }
    QString appDir() const { return m_dir->filePath(QStringLiteral("app")); }
    void verifyOldVersion() const;
    QString runCheck();

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<ReleaseServer> m_server;
    QByteArray m_library;
};

void TestUpdate::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    m_library = QByteArray(200000, 'q');

    write(app(QStringLiteral("ClipStudio.exe")), "old exe");
    write(app(QStringLiteral("library.dll")), m_library);
    write(app(QStringLiteral("qml/Gone.qml")), "gone");
    write(app(QStringLiteral("unins000.exe")), "uninstaller");
    write(app(QStringLiteral("notes.txt")), "user file");
    write(app(QStringLiteral("files.txt")), "ClipStudio.exe\nfiles.txt\nlibrary.dll\nqml/Gone.qml\n../outside.txt\n");
    write(m_dir->filePath(QStringLiteral("outside.txt")), "outside");

    const QString release = m_dir->filePath(QStringLiteral("release"));
    write(release + QStringLiteral("/ClipStudio.exe"), "new exe");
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
}

void TestUpdate::verifyOldVersion() const
{
    QCOMPARE(read(app(QStringLiteral("ClipStudio.exe"))), QByteArray("old exe"));
    QCOMPARE(read(app(QStringLiteral("library.dll"))), m_library);
    QCOMPARE(read(app(QStringLiteral("qml/Gone.qml"))), QByteArray("gone"));
    QVERIFY(!QFile::exists(app(QStringLiteral("qml/New.qml"))));
}

QString TestUpdate::runCheck()
{
    Updater::Options options;
    options.appDir = appDir();
    options.currentVersion = QStringLiteral("1.0.0");
    options.releasesUrl = m_server->url();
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
    for (const char* path : {"", "/etc", "../a", "a/../b", "a//b", "C:/a", "a\\b", ".update/x", "unins000.exe", "a./b", "a "}) {
        QVERIFY2(!update::isSafePath(QString::fromLatin1(path)), path);
    }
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
#ifndef _WIN32
    QSKIP("In-place updates are Windows only.");
#endif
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
#ifndef _WIN32
    QSKIP("In-place updates are Windows only.");
#endif
    QCOMPARE(runCheck(), QStringLiteral("ready"));
    QVERIFY(update::apply(appDir(), QStringLiteral("1.0.0")));
    QCOMPARE(read(app(QStringLiteral("ClipStudio.exe"))), QByteArray("new exe"));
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
#ifndef _WIN32
    QSKIP("In-place updates are Windows only.");
#endif
    QCOMPARE(runCheck(), QStringLiteral("ready"));
    QVERIFY(update::apply(appDir(), QStringLiteral("1.0.0")));
    QVERIFY(update::rollback(appDir(), true));
    verifyOldVersion();
    QCOMPARE(update::failedVersion(appDir()), QStringLiteral("1.1.0"));
    QCOMPARE(runCheck(), QStringLiteral("current"));
}

void TestUpdate::testResumesAfterInterruption()
{
#ifndef _WIN32
    QSKIP("In-place updates are Windows only.");
#endif
    QCOMPARE(runCheck(), QStringLiteral("ready"));
    QVERIFY(update::apply(appDir(), QStringLiteral("1.0.0")));
    QVERIFY(update::wasInterrupted(appDir(), QStringLiteral("1.0.0")));
    QVERIFY(update::rollback(appDir(), false));
    verifyOldVersion();
    QVERIFY(!update::wasInterrupted(appDir(), QStringLiteral("1.0.0")));
    QCOMPARE(runCheck(), QStringLiteral("ready"));
}

void TestUpdate::testDamagedDownload()
{
#ifndef _WIN32
    QSKIP("In-place updates are Windows only.");
#endif
    QByteArray& pack = m_server->files[QStringLiteral("/download/v1.1.0/update-windows-x64.pack")];
    pack.fill('x');
    QTest::ignoreMessage(QtWarningMsg, "Updater: a downloaded file is damaged");
    QCOMPARE(runCheck(), QStringLiteral("error"));
    QVERIFY(update::readyVersion(appDir(), QStringLiteral("1.0.0")).isEmpty());
    verifyOldVersion();
}

void TestUpdate::testServerWithoutRanges()
{
#ifndef _WIN32
    QSKIP("In-place updates are Windows only.");
#endif
    m_server->ignoreRanges = true;
    QCOMPARE(runCheck(), QStringLiteral("error"));
    verifyOldVersion();
}

void TestUpdate::testDamagedStagingIsNotApplied()
{
#ifndef _WIN32
    QSKIP("In-place updates are Windows only.");
#endif
    QCOMPARE(runCheck(), QStringLiteral("ready"));
    write(update::stagedFilePath(appDir(), QStringLiteral("ClipStudio.exe")), "tampered");
    QVERIFY(!update::apply(appDir(), QStringLiteral("1.0.0")));
    verifyOldVersion();
    QVERIFY(update::readyVersion(appDir(), QStringLiteral("1.0.0")).isEmpty());
}

void TestUpdate::testNoUpdate()
{
#ifndef _WIN32
    QSKIP("In-place updates are Windows only.");
#endif
    QByteArray& manifest = m_server->files[QStringLiteral("/latest/download/update-windows-x64.json")];
    manifest.replace("1.1.0", "1.0.0");
    QCOMPARE(runCheck(), QStringLiteral("current"));
    QVERIFY(!QFile::exists(update::stagingDir(appDir())));
    m_server->files.clear();
    QCOMPARE(runCheck(), QStringLiteral("error"));
}

QTEST_GUILESS_MAIN(TestUpdate)
#include "test_update.moc"
