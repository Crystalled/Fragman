#include "core/ProblemReport.h"
#include "core/WindowKeys.h"
#include "core/AppCore.h"
#include "core/ConfigManager.h"
#include "core/FormerName.h"
#if defined(__linux__)
#include "core/LinuxDesktopIntegration.h"
#include "core/LinuxHotkeyBackend.h"
#endif

#include <QUrlQuery>
#include <QApplication>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>

using namespace fragman;

class TestCore : public QObject {
    Q_OBJECT

private slots:
    void testProblemReport();
    void testWindowKeys();
    void initTestCase();
    void testConfigManagerDefaultsAndPersistence();
    void testConfigSaveCoalescing();
    void testFilesArePrivate();
#if defined(__linux__)
    void testDesktopEntry();
    void testShortcutKeyCodes();
    void testCommandShortcutProgram();
#endif
    void testRotatingLoggerAndSqlite();
    void testSingleInstanceLockAndWakeup();
    void testQmlEngineFullTeardownAndRecreation();
    void testLanguageSwitch();
    void testFormerShortcutsAreRenamed();
};

void TestCore::initTestCase()
{
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    qApp->setQuitOnLastWindowClosed(false);
}

void TestCore::testConfigManagerDefaultsAndPersistence()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString cfgPath = tempDir.filePath(QStringLiteral("nested/config.json"));
    {
        ConfigManager cfg(cfgPath);
        QVERIFY(cfg.load());
        QVERIFY(QFile::exists(cfgPath));

        QCOMPARE(cfg.language(), QStringLiteral("en_US"));
        QCOMPARE(cfg.cornerRadiusPreset(), QStringLiteral("balanced"));
        QCOMPARE(cfg.osdProgressStyle(), QStringLiteral("ring"));
        QCOMPARE(cfg.osdOnScreenshot(), true);
        QCOMPARE(cfg.startPage(), QStringLiteral("home"));
        QCOMPARE(cfg.osdGlassEffect(), false);
        QCOMPARE(cfg.windowWidth(), 1180);
        QCOMPARE(cfg.windowHeight(), 740);
        QCOMPARE(cfg.value(QStringLiteral("capture"), QStringLiteral("replayEnabled")).toBool(), false);
        QCOMPARE(cfg.value(QStringLiteral("capture"), QStringLiteral("lowVramOptimization")).toBool(), true);
        QCOMPARE(cfg.libraryCardSize(), 1);
        QCOMPARE(cfg.exportUseGpuFast(), false);
        QCOMPARE(cfg.rootObject().value(QStringLiteral("audio")).toArray().size(), 4);

        QVERIFY(cfg.setValue(QStringLiteral("general"), QStringLiteral("language"), QStringLiteral("tr_TR")));
        QVERIFY(cfg.setValue(QStringLiteral("appearance"), QStringLiteral("osdProgressStyle"), QStringLiteral("bar")));
        QVERIFY(cfg.setValue(QStringLiteral("appearance"), QStringLiteral("osdGlassEffect"), true));
        QVERIFY(cfg.setValue(QStringLiteral("general"), QStringLiteral("libraryCardSize"), 2));
        QVERIFY(cfg.setValue(QStringLiteral("general"), QStringLiteral("startPage"), QStringLiteral("clips")));
        QVERIFY(cfg.setValue(QStringLiteral("general"), QStringLiteral("exportUseGpuFast"), true));
        QVERIFY(cfg.setValue(QStringLiteral("capture"), QStringLiteral("replayDurationSec"), 45));
        QVERIFY(cfg.setWindowSize(1280, 800));
        QVERIFY(!cfg.windowPosition());
        cfg.setWindowPlacement(QPoint(-900, 40), false);
        cfg.setWindowPlacement(QPoint(0, 0), true);
        QCOMPARE(cfg.windowPosition().value(), QPoint(-900, 40));
        QVERIFY(cfg.windowMaximized());
        cfg.setPlayerVolume(35);
        QCOMPARE(cfg.playerVolume(), 35);
    }

    {
        ConfigManager reloaded(cfgPath);
        QVERIFY(reloaded.load());
        QCOMPARE(reloaded.language(), QStringLiteral("tr_TR"));
        QCOMPARE(reloaded.osdProgressStyle(), QStringLiteral("bar"));
        QCOMPARE(reloaded.osdGlassEffect(), true);
        QCOMPARE(reloaded.libraryCardSize(), 2);
        QCOMPARE(reloaded.startPage(), QStringLiteral("clips"));
        QCOMPARE(reloaded.exportUseGpuFast(), true);
        QCOMPARE(reloaded.value(QStringLiteral("capture"), QStringLiteral("replayDurationSec")).toInt(), 45);
        QCOMPARE(reloaded.windowWidth(), 1280);
        QCOMPARE(reloaded.windowHeight(), 800);

        QVERIFY(reloaded.setValue(QStringLiteral("general"), QStringLiteral("language"), QStringLiteral("en_US")));
        QVERIFY(reloaded.setValue(QStringLiteral("appearance"), QStringLiteral("osdProgressStyle"), QStringLiteral("bogus")));
    }

    {
        ConfigManager reloaded2(cfgPath);
        QVERIFY(reloaded2.load());
        QCOMPARE(reloaded2.language(), QStringLiteral("en_US"));
        QCOMPARE(reloaded2.osdProgressStyle(), QStringLiteral("ring"));
    }

    {
        QFile broken(cfgPath);
        QVERIFY(broken.open(QIODevice::WriteOnly | QIODevice::Truncate));
        broken.write("{not valid json");
        broken.close();

        ConfigManager recovered(cfgPath);
        QVERIFY(recovered.load());
        QCOMPARE(recovered.language(), QStringLiteral("en_US"));
        QCOMPARE(recovered.osdProgressStyle(), QStringLiteral("ring"));
        QCOMPARE(recovered.osdGlassEffect(), false);
        QCOMPARE(recovered.windowWidth(), 1180);

        QFile backup(cfgPath + QStringLiteral(".corrupt"));
        QVERIFY(backup.open(QIODevice::ReadOnly));
        QCOMPARE(backup.readAll(), QByteArray("{not valid json"));
    }
}

void TestCore::testConfigSaveCoalescing()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString cfgPath = tempDir.filePath(QStringLiteral("config.json"));
    const auto durationOnDisk = [&cfgPath]() {
        QFile file(cfgPath);
        return file.open(QIODevice::ReadOnly)
            ? QJsonDocument::fromJson(file.readAll())[QStringLiteral("capture")][QStringLiteral("replayDurationSec")].toInt()
            : -1;
    };
    const auto setDuration = [](ConfigManager& cfg, int seconds) {
        return cfg.setValue(QStringLiteral("capture"), QStringLiteral("replayDurationSec"), seconds);
    };

    {
        ConfigManager cfg(cfgPath);
        QVERIFY(cfg.load());
        QVERIFY(setDuration(cfg, 40));
        QCOMPARE(durationOnDisk(), 40);
        for (int seconds = 41; seconds <= 60; ++seconds) {
            QVERIFY(setDuration(cfg, seconds));
        }
        QTRY_COMPARE(durationOnDisk(), 60);
        QVERIFY(setDuration(cfg, 70));
        QVERIFY(setDuration(cfg, 71));
    }
    QCOMPARE(durationOnDisk(), 71);
}

#if defined(__linux__)
void TestCore::testDesktopEntry()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QList<QByteArray> names{"XDG_DATA_HOME", "XDG_DATA_DIRS", "APPIMAGE", "APPDIR"};
    QList<QByteArray> saved;
    for (const QByteArray& name : names) {
        saved << (qEnvironmentVariableIsSet(name) ? qgetenv(name) : QByteArray());
    }
    const auto restoreEnv = qScopeGuard([&]() {
        for (qsizetype i = 0; i < names.size(); ++i) {
            saved[i].isNull() ? qunsetenv(names[i]) : qputenv(names[i], saved[i]);
        }
    });
    const auto writeFile = [](const QString& path, const QByteArray& content) {
        QFile file(path);
        return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly) &&
               file.write(content) == content.size();
    };
    const auto readFile = [](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };

    qputenv("XDG_DATA_HOME", QFile::encodeName(tempDir.filePath(QStringLiteral("home"))));
    qputenv("XDG_DATA_DIRS", QFile::encodeName(tempDir.filePath(QStringLiteral("sys"))));
    qunsetenv("APPIMAGE");
    qunsetenv("APPDIR");
    const QString entry = tempDir.filePath(QStringLiteral("home/applications/fragman.desktop"));

    QCOMPARE(launchCommandPath(), QCoreApplication::applicationFilePath());
    QVERIFY(ensureDesktopEntry());
    QVERIFY(readFile(entry).contains("Exec=\"" + QCoreApplication::applicationFilePath().toUtf8() + "\"\n"));
    QVERIFY(QFile::exists(tempDir.filePath(QStringLiteral("home/icons/hicolor/256x256/apps/fragman.png"))));

    const QString appImage = tempDir.filePath(QStringLiteral("My $App 100%.AppImage"));
    QVERIFY(writeFile(appImage, "x"));
    qputenv("APPIMAGE", QFile::encodeName(appImage));
    // Started by a launcher that is an AppImage itself.
    qputenv("APPDIR", QFile::encodeName(tempDir.path()));
    QCOMPARE(launchCommandPath(), QCoreApplication::applicationFilePath());
    qputenv("APPDIR", QFile::encodeName(QCoreApplication::applicationDirPath()));
    QCOMPARE(launchCommandPath(), appImage);
    QVERIFY(desktopExecArgument(QStringLiteral("/a\nExec=b")).isEmpty());
    QVERIFY(ensureDesktopEntry());
    QVERIFY(readFile(entry).contains("/My \\\\$App 100%%.AppImage\"\n"));

    const QString systemEntry = tempDir.filePath(QStringLiteral("sys/applications/fragman.desktop"));
    QVERIFY(writeFile(systemEntry, "[Desktop Entry]\n"));
    QVERIFY(ensureDesktopEntry());
    QVERIFY(!QFile::exists(entry));
    QVERIFY(QFile::remove(systemEntry));

    const QByteArray foreign("[Desktop Entry]\nName=Mine\n");
    QVERIFY(writeFile(entry, foreign));
    QVERIFY(ensureDesktopEntry());
    QCOMPARE(readFile(entry), foreign);
}
#endif

void TestCore::testRotatingLoggerAndSqlite()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Test_Log_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;

    AppCore core(opts);
    QVERIFY(core.initialize());
    QVERIFY(!core.sqliteVersion().isEmpty());
    QVERIFY(QFile::exists(opts.logFilePath));

    QFile logFile(opts.logFilePath);
    QVERIFY(logFile.open(QIODevice::ReadOnly));
    const QByteArray contents = logFile.readAll();
    QVERIFY(contents.contains("AppCore initialized"));
    QVERIFY(contents.contains(core.sqliteVersion().toUtf8()));
}

void TestCore::testFilesArePrivate()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const auto othersMayRead = [](const QString& path) {
        return QFile::permissions(path).testAnyFlags(QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther);
    };
    const auto writeOpen = [](const QString& path, const QByteArray& data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() &&
            file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
    };

    const QString cfgPath = tempDir.filePath(QStringLiteral("config.json"));
    {
        ConfigManager fresh(cfgPath);
        QVERIFY(fresh.load());
        QVERIFY(!othersMayRead(cfgPath));
    }
    QFile saved(cfgPath);
    QVERIFY(saved.open(QIODevice::ReadOnly));
    const QByteArray json = saved.readAll();
    saved.close();

    const QString logPath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    const QString oldLogPath = tempDir.filePath(QStringLiteral("logs/fragman.1.log"));
    QVERIFY(QDir().mkpath(tempDir.filePath(QStringLiteral("logs"))));
    QVERIFY(writeOpen(cfgPath, json));
    QVERIFY(writeOpen(logPath, "old\n"));
    QVERIFY(writeOpen(oldLogPath, "older\n"));
    QVERIFY(othersMayRead(cfgPath));

    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Test_Private_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = cfgPath;
    opts.logFilePath = logPath;
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    AppCore core(opts);
    QVERIFY(core.initialize());
    for (const QString& path : {cfgPath, logPath, oldLogPath}) {
        QVERIFY2(!othersMayRead(path), qPrintable(path));
    }
    QVERIFY(core.configManager()->setValue(QStringLiteral("general"), QStringLiteral("language"), QStringLiteral("tr_TR")));
    QVERIFY(core.configManager()->save());
    QVERIFY(!othersMayRead(cfgPath));
#else
    QSKIP("The folders of a Windows user are private already.");
#endif
}

void TestCore::testSingleInstanceLockAndWakeup()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString key = QStringLiteral("Fragman_Test_Lock_%1").arg(QUuid::createUuid().toString(QUuid::Id128));

    AppCore::Options firstOpts;
    firstOpts.instanceKey = key;
    firstOpts.configFilePath = tempDir.filePath(QStringLiteral("first/config.json"));
    firstOpts.logFilePath = tempDir.filePath(QStringLiteral("first/fragman.log"));
    firstOpts.enableTray = false;
    firstOpts.enableNativeHotkeys = false;
    firstOpts.enableNativeSystemIntegration = false;
    firstOpts.scanLibraryOnStartup = false;

    AppCore first(firstOpts);
    QVERIFY(first.acquireSingleInstanceLock());
    QVERIFY(first.initialize());
    QVERIFY(!first.isWindowOpen());

    AppCore::Options secondOpts;
    secondOpts.instanceKey = key;
    secondOpts.configFilePath = tempDir.filePath(QStringLiteral("second/config.json"));
    secondOpts.logFilePath = tempDir.filePath(QStringLiteral("second/fragman.log"));
    secondOpts.enableTray = false;
    secondOpts.enableNativeHotkeys = false;
    secondOpts.enableNativeSystemIntegration = false;
    secondOpts.scanLibraryOnStartup = false;

    AppCore second(secondOpts);
    QVERIFY(!second.acquireSingleInstanceLock());

    QTRY_VERIFY_WITH_TIMEOUT(first.isWindowOpen(), 3000);
    QCOMPARE(first.engineGeneration(), 1);
#ifdef Q_OS_UNIX
    // An older version looks for the lock in the temporary folder.
    QLockFile former(QDir(QDir::tempPath()).filePath(key + QStringLiteral(".lock")));
    former.setStaleLockTime(0);
    QVERIFY(!former.tryLock(0));
#endif

    first.requestUiTeardown();
    QTRY_VERIFY_WITH_TIMEOUT(!first.isWindowOpen(), 3000);
    QCOMPARE(first.teardownCount(), 1);

    QVERIFY(AppCore::notifyExistingInstance(key));
    QTRY_VERIFY_WITH_TIMEOUT(first.isWindowOpen(), 3000);
    QCOMPARE(first.engineGeneration(), 2);
}

void TestCore::testQmlEngineFullTeardownAndRecreation()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Test_Ui_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;

    AppCore core(opts);
    QVERIFY(core.initialize());
    QCOMPARE(core.qmlEngine(), nullptr);
    QCOMPARE(core.mainWindow(), nullptr);
    QCOMPARE(core.isWindowOpen(), false);
    QCOMPARE(core.engineGeneration(), 0);
    QCOMPARE(core.teardownCount(), 0);

    core.openWindow();
    QVERIFY(core.qmlEngine() != nullptr);
    QVERIFY(core.mainWindow() != nullptr);
    QVERIFY(core.isWindowOpen());
    QCOMPARE(core.engineGeneration(), 1);
    QCOMPARE(core.mainWindow()->color(), QColor(QStringLiteral("#070708")));
    QVERIFY(core.mainWindow()->flags().testFlag(Qt::FramelessWindowHint));
    QVERIFY(core.mainWindow()->findChild<QObject*>(QStringLiteral("customTitleBar")) != nullptr);
    QVERIFY(core.mainWindow()->findChild<QObject*>(QStringLiteral("windowMinimizeButton")) != nullptr);
    QVERIFY(core.mainWindow()->findChild<QObject*>(QStringLiteral("windowMaximizeButton")) != nullptr);
    QVERIFY(core.mainWindow()->findChild<QObject*>(QStringLiteral("windowCloseButton")) != nullptr);

    QPointer<QQmlApplicationEngine> enginePtr1(core.qmlEngine());
    QPointer<QQuickWindow> windowPtr1(core.mainWindow());
    QVERIFY(!enginePtr1.isNull());
    QVERIFY(!windowPtr1.isNull());

    core.requestUiTeardown();
    QTRY_VERIFY_WITH_TIMEOUT(enginePtr1.isNull() && windowPtr1.isNull(), 3000);
    QCOMPARE(core.qmlEngine(), nullptr);
    QCOMPARE(core.mainWindow(), nullptr);
    QCOMPARE(core.isWindowOpen(), false);
    QCOMPARE(core.teardownCount(), 1);

    core.openWindow();
    QVERIFY(core.qmlEngine() != nullptr);
    QVERIFY(core.mainWindow() != nullptr);
    QVERIFY(core.isWindowOpen());
    QCOMPARE(core.engineGeneration(), 2);

    QPointer<QQmlApplicationEngine> enginePtr2(core.qmlEngine());
    QPointer<QQuickWindow> windowPtr2(core.mainWindow());

    core.requestUiTeardown();
    QTRY_VERIFY_WITH_TIMEOUT(enginePtr2.isNull() && windowPtr2.isNull(), 3000);
    QCOMPARE(core.isWindowOpen(), false);
    QCOMPARE(core.teardownCount(), 2);
}

#if defined(__linux__)
void TestCore::testCommandShortcutProgram()
{
    QTemporaryDir dir;
    const auto program = [&dir](const QByteArray& body) {
        const QString path = dir.filePath(QStringLiteral("shortcut.desktop"));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return QStringLiteral("unwritable");
        }
        file.write(body);
        file.close();
        return LinuxHotkeyBackend::commandShortcutProgram(path);
    };
    const QByteArray flag = "X-KDE-GlobalAccel-CommandShortcut=true\n";
    QCOMPARE(program("[Desktop Entry]\nExec=flameshot gui --clipboard\nName=a\n" + flag), QStringLiteral("Flameshot"));
    QCOMPARE(program("[Desktop Entry]\nExec=\"/opt/my tools/grim\" -g\nName=a\n" + flag), QStringLiteral("Grim"));
    QCOMPARE(program("[Desktop Entry]\nExec=flameshot\nName=Flameshot\n"), QString());
    QCOMPARE(program("[Desktop Entry]\nExec=sh -c 'x'\nName=a\n" + flag), QString());
    QCOMPARE(program("[Desktop Entry]\nName=a\n" + flag + "[Desktop Action b]\nExec=other\n"), QString());
    QCOMPARE(LinuxHotkeyBackend::commandShortcutProgram(QString()), QString());
}

void TestCore::testShortcutKeyCodes()
{
    const auto parse = [](const QString& sequence) {
        return HotkeyManager::parseSequence(HotkeyManager::HotkeyAction::SaveReplay, QStringLiteral("saveReplay"), sequence);
    };
    const QList<QPair<QString, int>> keys{
        {QStringLiteral("Insert"), Qt::Key_Insert},
        {QStringLiteral("Alt+F10"), int(Qt::AltModifier) | Qt::Key_F10},
        {QStringLiteral("Ctrl+Shift+S"), int(Qt::ControlModifier) | int(Qt::ShiftModifier) | Qt::Key_S},
        {QStringLiteral("Win+Num5"), int(Qt::MetaModifier) | int(Qt::KeypadModifier) | Qt::Key_5},
    };
    for (const auto& [sequence, key] : keys) {
        const HotkeyManager::HotkeyBinding binding = parse(sequence);
        QVERIFY2(binding.valid, qPrintable(sequence));
        QCOMPARE(LinuxHotkeyBackend::qtKeyFor(binding), key);
        QCOMPARE(LinuxHotkeyBackend::sequenceFromQtKey(key), binding.sequence);
    }
    QCOMPARE(LinuxHotkeyBackend::qtKeyFor(parse(QStringLiteral("Mouse4"))), 0);
    QCOMPARE(HotkeyManager::fromXdgTriggerDescription(QStringLiteral("Ins")), QStringLiteral("Insert"));
}
#endif

void TestCore::testFormerShortcutsAreRenamed()
{
#ifndef _WIN32
    QSKIP("Shortcuts are a Windows feature.");
#else
    QTemporaryDir dir;
    const auto touch = [](const QString& path) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write("x") == 1;
    };
    const QString app = dir.filePath(QStringLiteral("app"));
    const QString desktop = dir.filePath(QStringLiteral("desktop"));
    const QString other = dir.filePath(QStringLiteral("other"));
    QVERIFY(touch(app + QStringLiteral("/ClipStudio.exe")));
    QVERIFY(touch(app + QStringLiteral("/Fragman.exe")));
    QVERIFY(touch(other + QStringLiteral("/ClipStudio.exe")));
    QVERIFY(QDir().mkpath(desktop));
    QVERIFY(QFile::link(app + QStringLiteral("/ClipStudio.exe"), desktop + QStringLiteral("/ClipStudio.lnk")));
    QVERIFY(QFile::link(other + QStringLiteral("/ClipStudio.exe"), other + QStringLiteral("/ClipStudio.lnk")));

    former_name::renameShortcuts({desktop, other, dir.filePath(QStringLiteral("missing"))}, app);

    QVERIFY(!QFile::exists(desktop + QStringLiteral("/ClipStudio.lnk")));
    QCOMPARE(QFileInfo(QFile::symLinkTarget(desktop + QStringLiteral("/Fragman.lnk"))),
             QFileInfo(app + QStringLiteral("/Fragman.exe")));
    // A shortcut to another copy stays.
    QVERIFY(QFile::exists(other + QStringLiteral("/ClipStudio.lnk")));
    QVERIFY(!QFile::exists(other + QStringLiteral("/Fragman.lnk")));
#endif
}

void TestCore::testLanguageSwitch()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Test_I18n_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;

    AppCore core(opts);
    QVERIFY(core.initialize());
    QCOMPARE(core.currentLanguage(), QStringLiteral("en_US"));
    QCOMPARE(core.configManager()->language(), QStringLiteral("en_US"));
    QCOMPARE(core.statusText(), QStringLiteral("Ready"));

    core.setLanguage(QStringLiteral("tr_TR"));
    QCOMPARE(core.currentLanguage(), QStringLiteral("tr_TR"));
    QCOMPARE(core.configManager()->language(), QStringLiteral("tr_TR"));
    QCOMPARE(core.statusText(), QStringLiteral("Haz\u0131r"));

    core.openWindow();
    QVERIFY(core.isWindowOpen());

    core.setLanguage(QStringLiteral("en_US"));
    QCOMPARE(core.currentLanguage(), QStringLiteral("en_US"));
    QCOMPARE(core.configManager()->language(), QStringLiteral("en_US"));
    QCOMPARE(core.statusText(), QStringLiteral("Ready"));

    core.setLanguage(QStringLiteral("tr_TR"));
    QCOMPARE(core.currentLanguage(), QStringLiteral("tr_TR"));
    QCOMPARE(core.statusText(), QStringLiteral("Haz\u0131r"));

    core.setLanguage(QStringLiteral("en_US"));
    QCOMPARE(core.currentLanguage(), QStringLiteral("en_US"));
    QCOMPARE(core.statusText(), QStringLiteral("Ready"));
}

void TestCore::testProblemReport()
{
    const QString home = QStringLiteral("C:/Users/Umut");
    QCOMPARE(problem_report::withoutPersonal(
                 QStringLiteral("a C:/Users/umut/x b C:\\\\Users\\\\Umut\\\\y Umut umutlu").replace(QStringLiteral("\\\\"), QStringLiteral("\\")),
                 home, QStringLiteral("Umut")),
             QStringLiteral("a ~/x b ~\\y user umutlu"));

    QString log = QStringLiteral("[2026-01-01 10:00:00.000] [error] broken\n");
    for (int i = 0; i < 2000; ++i) {
        log += QStringLiteral("[2026-01-01 10:00:01.000] [info] line %1\n\tdetail\n").arg(i);
    }
    const QString part = problem_report::excerpt(log, 1000);
    QVERIFY(part.startsWith(QStringLiteral("[10:00:00.000] [error] broken")));
    QVERIFY(part.endsWith(QStringLiteral("line 1999")));
    QVERIFY(!part.contains(QStringLiteral("detail")));
    QVERIFY(QUrl::toPercentEncoding(part).size() <= 1000);

    const QString what = QString(600, QChar(0x015f)) + QStringLiteral(" & # + %");
    const QUrl url = problem_report::issueUrl(what, QStringLiteral("1.0"), QStringLiteral("Windows 11"), log);
    QVERIFY(url.isValid());
    QVERIFY(url.toEncoded().size() <= 5200);
    const QUrlQuery query(url);
    QCOMPARE(query.queryItemValue(QStringLiteral("what"), QUrl::FullyDecoded), what);
    QVERIFY(!query.queryItemValue(QStringLiteral("log"), QUrl::FullyDecoded).isEmpty());

    const QUrl mail = problem_report::mailUrl(QStringLiteral("a@example.org"), what, QStringLiteral("1.0"), QStringLiteral("Windows 11"), log);
    QVERIFY(mail.toEncoded().startsWith("mailto:a@example.org?subject=Fragman%201.0&body="));
    QVERIFY2(mail.toEncoded().size() <= 2000, mail.toEncoded().constData());
}

void TestCore::testWindowKeys()
{
    QTemporaryDir dir;
    ConfigManager config(dir.filePath(QStringLiteral("config.json")));
    QVERIFY(config.load());
    QVERIFY(config.isNew());
    QCOMPARE(config.replayDurationSec(), 30);
    WindowKeys keys(&config);
    const auto keyOf = [&](const char* name) { return keys.keys().value(QLatin1String(name)).toStringList(); };
    QCOMPARE(keyOf("play"), QStringList{QStringLiteral("Space")});
    QVERIFY(!keys.customized());
    QVERIFY(keys.isPlayKey(Qt::Key_Space));

    QVERIFY(!keys.assign(QStringLiteral("play"), Qt::Key_Shift, Qt::ShiftModifier));
    QVERIFY(keys.assign(QStringLiteral("play"), Qt::Key_P, Qt::ControlModifier | Qt::KeypadModifier));
    QCOMPARE(keyOf("play"), QStringList{QStringLiteral("Ctrl+P")});
    QVERIFY(keys.isPlayKey(Qt::Key_P) && !keys.isPlayKey(Qt::Key_Space));
    keys.clear(QStringLiteral("mute"));
    QVERIFY(keyOf("mute").isEmpty());
    QVERIFY(keys.tips().value(QStringLiteral("mute")).toString().isEmpty());

    const auto conflicts = [&]() {
        QStringList names;
        for (const QVariant& group : keys.groups()) {
            for (const QVariant& row : group.toMap().value(QStringLiteral("rows")).toList()) {
                if (row.toMap().value(QStringLiteral("conflicted")).toBool()) {
                    names.append(row.toMap().value(QStringLiteral("name")).toString());
                }
            }
        }
        return names;
    };
    // The viewer and the editor are never open together, so both can use the arrows.
    QVERIFY(conflicts().isEmpty());
    QVERIFY(keys.assign(QStringLiteral("faster"), Qt::Key_S, Qt::NoModifier));
    QCOMPARE(conflicts(), (QStringList{QStringLiteral("slower"), QStringLiteral("faster")}));

    ConfigManager again(dir.filePath(QStringLiteral("config.json")));
    QVERIFY(config.save());
    QVERIFY(again.load());
    QVERIFY(!again.isNew());
    QCOMPARE(WindowKeys(&again).keys().value(QStringLiteral("play")).toStringList(), QStringList{QStringLiteral("Ctrl+P")});
    keys.reset(QStringLiteral("play"));
    QCOMPARE(keyOf("play"), QStringList{QStringLiteral("Space")});
    QVERIFY(keyOf("mute").isEmpty());
    QVERIFY(keys.groups().at(0).toMap().value(QStringLiteral("customized")).toBool());
    keys.resetGroup(0);
    QCOMPARE(keyOf("mute"), QStringList{QStringLiteral("M")});
    QVERIFY(!keys.groups().at(0).toMap().value(QStringLiteral("customized")).toBool());
    QCOMPARE(keyOf("faster"), QStringList{QStringLiteral("S")});
    keys.resetGroup(1);
    QVERIFY(conflicts().isEmpty());
    QVERIFY(!keys.customized());
}

QTEST_MAIN(TestCore)
#include "test_core.moc"
