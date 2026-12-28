#include "capture/AudioHistory.h"
#include "capture/AudioRouting.h"
#include "capture/CleanupQueue.h"
#include "capture/ICaptureBackend.h"
#include "capture/LinuxObsBackend.h"
#include "capture/ObsCommon.h"
#include "capture/ScreenshotService.h"
#include "capture/WindowsObsBackend.h"
#include "library/Database.h"
#include "core/AppCore.h"
#include "core/ConfigManager.h"
#include "core/HotkeyManager.h"
#include "core/Watchdog.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QImage>
#include <QMimeData>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>

#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <memory>
#include <vector>

using namespace fragman;

namespace {

class MockCaptureBackend final : public ICaptureBackend {
public:
    bool initialize(const CaptureConfig& cfg) override
    {
        lastConfig = cfg;
        initialized = true;
        return true;
    }

    void shutdown() override
    {
        replayArmedState = false;
        recordingState = false;
        initialized = false;
        healthState = CaptureHealth::Idle;
    }

    bool hasLiveAudioTrack(int) const override
    {
        return liveTracks;
    }

    bool armReplay(int seconds, int maxRamMb) override
    {
        ++armCount;
        lastReplaySeconds = seconds;
        lastReplayMaxRamMb = maxRamMb;
        replayArmedState = true;
        healthState = CaptureHealth::Healthy;
        return true;
    }

    void disarmReplay() override
    {
        replayArmedState = false;
        if (!recordingState) {
            healthState = CaptureHealth::Idle;
        }
    }

    void setGameName(const std::string& game) override { gameName = game; }
    std::string lastOutputPath() const override { return outputPath; }

    bool saveReplay() override
    {
        if (!replayArmedState) {
            return false;
        }
        ++saveReplayCalls;
        return true;
    }

    bool startRecording() override
    {
        recordingState = true;
        healthState = CaptureHealth::Healthy;
        return true;
    }

    void stopRecording() override
    {
        recordingState = false;
        if (!replayArmedState) {
            healthState = CaptureHealth::Idle;
        }
    }

    std::vector<AudioSourceInfo> enumerateAudioSources() override
    {
        return audioSources;
    }

    std::vector<AudioSourceInfo> enumerateAudioDevicesOnly() override
    {
        ++audioEnumCalls;
        return audioSources;
    }

    std::vector<MonitorInfo> enumerateMonitors() override
    {
        return monitors;
    }

    ActiveWindowInfo getActiveWindow() override
    {
        return ActiveWindowInfo{"Mock Game", program, "C:/Games/game.exe", 2560, 1440, activeWindowIsGame, activeWindowIsGame, activeProcessId};
    }

    EncoderCapabilities detectHardwareEncoders() override
    {
        EncoderCapabilities caps;
        caps.nvencH264 = true;
        caps.nvencHevc = true;
        caps.x264 = true;
        return caps;
    }

    bool isAvailable() const override { return initialized; }
    bool isReplayArmed() const override { return replayArmedState; }
    bool isRecording() const override { return recordingState; }
    bool sharingRefused() override { return std::exchange(refused, false); }
    bool refused = false;

    CaptureHealthSnapshot healthSnapshot() const override
    {
        CaptureHealthSnapshot snap;
        snap.state = (replayArmedState || recordingState) ? healthState : CaptureHealth::Idle;
        snap.replayActive = replayArmedState;
        snap.recordingActive = recordingState;
        snap.frameCounter = frameCounter;
        snap.activeCaptureMethod = lastConfig.method;
        snap.finishingFile = finishingFile;
        return snap;
    }

    bool recoverPipeline() override
    {
        ++recoverCalls;
        if (failRecovery) {
            return false;
        }
        healthState = (replayArmedState || recordingState) ? CaptureHealth::Healthy : CaptureHealth::Idle;
        ++frameCounter;
        return true;
    }

    CaptureConfig lastConfig;
    bool initialized = false;
    std::string program = "game.exe";
    bool activeWindowIsGame = true;
    unsigned long activeProcessId = 0;
    std::string gameName;
    std::string outputPath;
    bool replayArmedState = false;
    bool recordingState = false;
    bool failRecovery = false;
    bool finishingFile = false;
    CaptureHealth healthState = CaptureHealth::Idle;
    std::uint64_t frameCounter = 10;
    int armCount = 0;
    bool liveTracks = false;
    int lastReplaySeconds = 0;
    int lastReplayMaxRamMb = 0;
    int saveReplayCalls = 0;
    int recoverCalls = 0;
    int audioEnumCalls = 0;
    std::vector<AudioSourceInfo> audioSources{
        {"out_main", "Headphones", false, false, true, true},
        {"Discord:Chrome_WidgetWin_1:Discord.exe", "Discord.exe — Discord", false, true, false, true},
        {"in_mic", "USB Mic", true, false, true, true},
    };
    std::vector<MonitorInfo> monitors{
        {0, "DISPLAY1", "Primary Display", 2560, 1440, true},
        {1, "DISPLAY2", "Secondary Display", 1920, 1080, false},
    };
};

}

class TestCapture : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void testObsPluginAllowlistAndForbiddenList();
    void testCleanupQueueDoesNotBlock();
    void testCleanupQueueReportsStuckJob();
    void testWatchdogWaitsForFinishingFile();
    void testEncoderSelectionAndLowVramSettings();
    void testDynamicResolutionsAndHybridMp4Specs();
    void testGameCaptureTwoSecondFallback();
    void testHotkeyManagerParsingConflictsAndPersistence();
    void testWatchdogSelfHealingAndIdleZeroVram();
    void testAppCoreCaptureLifecycleAndUiTeardown();
    void testAudioRoutingHelpersAndTrackConfig();
    void testProgramsGoToTheirOwnTrack();
    void testProgramsShareTheMixesOfATrack();
    void testMutingKeepsTheReplay();
    void testCaptureMethodAndMonitorSelection();
    void testGameSettingsFollowTheRunningGame();
    void testClipSavedDuringARecording();
    void testReplayModeAlwaysAndAutoGame();
    void testRecordingPathNeverOverwrites();
    void testScreenshotClipboardAndReentrancy();
#ifdef __linux__
    void testLinuxPluginAllowlistAndForbiddenList();
    void testLinuxEncoderSelection();
    void testLinuxNonGameProcesses();
    void testWatchdogPortalPendingGrace();
#endif
};

void TestCapture::initTestCase()
{
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    qApp->setQuitOnLastWindowClosed(false);
}

void TestCapture::testCleanupQueueDoesNotBlock()
{
    using namespace std::chrono_literals;
    CleanupQueue queue(60s, [] {});
    std::promise<void> release;
    const std::shared_future<void> released = release.get_future().share();
    std::vector<int> order;
    queue.add([&order, released] {
        released.wait();
        order.push_back(1);
    });
    queue.add([&order] { order.push_back(2); });

    QElapsedTimer clock;
    clock.start();
    QVERIFY(!queue.waitUntilIdle(100ms));
    QVERIFY(clock.elapsed() < 5000);
    QVERIFY(queue.busy());
    QVERIFY(queue.busyFor() >= 100ms);

    release.set_value();
    QVERIFY(queue.waitUntilIdle(10s));
    QVERIFY(!queue.busy());
    QCOMPARE(queue.busyFor().count(), 0);
    QCOMPARE(order, (std::vector<int>{1, 2}));

    queue.add([&order] { order.push_back(3); });
    QVERIFY(queue.waitUntilIdle(10s));
    QCOMPARE(order.size(), std::size_t{3});
}

void TestCapture::testCleanupQueueReportsStuckJob()
{
    using namespace std::chrono_literals;
    std::promise<void> release;
    std::atomic<int> stuck{0};
    CleanupQueue queue(50ms, [&] {
        ++stuck;
        release.set_value();
    });
    queue.add([&release] { release.get_future().wait(); });
    QVERIFY(queue.waitUntilIdle(10s));
    QCOMPARE(stuck.load(), 1);
}

void TestCapture::testWatchdogWaitsForFinishingFile()
{
    MockCaptureBackend backend;
    QVERIFY(backend.initialize(CaptureConfig{}));
    QVERIFY(backend.armReplay(60, 1024));
    backend.healthState = CaptureHealth::Healthy;
    backend.finishingFile = true;

    Watchdog watchdog(&backend, 40);
    for (int i = 0; i < 6; ++i) {
        watchdog.checkNow();
        QTest::qWait(25);
    }
    QCOMPARE(backend.recoverCalls, 0);

    backend.finishingFile = false;
    for (int i = 0; i < 6; ++i) {
        watchdog.checkNow();
        QTest::qWait(25);
    }
    QVERIFY(backend.recoverCalls >= 1);
}

void TestCapture::testObsPluginAllowlistAndForbiddenList()
{
    QVERIFY(WindowsObsBackend::isPluginAllowed("win-capture"));
    QVERIFY(WindowsObsBackend::isPluginAllowed("win-wasapi"));
    QVERIFY(WindowsObsBackend::isPluginAllowed("obs-nvenc"));
    QVERIFY(WindowsObsBackend::isPluginAllowed("enc-amf"));
    QVERIFY(WindowsObsBackend::isPluginAllowed("obs-qsv11"));
    QVERIFY(WindowsObsBackend::isPluginAllowed("obs-ffmpeg"));
    QVERIFY(WindowsObsBackend::isPluginAllowed("obs-x264"));
    QVERIFY(WindowsObsBackend::isPluginAllowed("win-capture.dll"));

    QVERIFY(!WindowsObsBackend::isPluginAllowed("obs-browser"));
    QVERIFY(!WindowsObsBackend::isPluginAllowed("obs-vst"));
    QVERIFY(!WindowsObsBackend::isPluginAllowed("obs-transitions"));
    QVERIFY(!WindowsObsBackend::isPluginAllowed("decklink"));
    QVERIFY(!WindowsObsBackend::isPluginAllowed("obs-websocket"));
    QVERIFY(!WindowsObsBackend::isPluginAllowed("vlc-video"));
}

void TestCapture::testEncoderSelectionAndLowVramSettings()
{
    CaptureConfig cfg;
    cfg.encoderPreference = EncoderPreference::AutoGpu;
    cfg.codec = VideoCodec::Av1;
    cfg.lowVramOptimization = true;

    EncoderCapabilities nvCaps;
    nvCaps.nvencH264 = true;
    nvCaps.nvencHevc = true;
    nvCaps.amfAv1 = true;
    const auto nvSpec = WindowsObsBackend::selectEncoder(cfg, nvCaps);
    QCOMPARE(QString::fromStdString(nvSpec.familyLabel), QStringLiteral("NVENC"));
    QCOMPARE(QString::fromStdString(nvSpec.obsEncoderId), QStringLiteral("jim_hevc_nvenc"));
    QCOMPARE(nvSpec.bFrames, 0);
    QCOMPARE(nvSpec.lookahead, false);
    QCOMPARE(nvSpec.adaptiveQuantization, false);

    EncoderCapabilities amfCaps;
    amfCaps.amfH264 = true;
    amfCaps.amfAv1 = true;
    const auto amfSpec = WindowsObsBackend::selectEncoder(cfg, amfCaps);
    QCOMPARE(QString::fromStdString(amfSpec.familyLabel), QStringLiteral("AMF"));
    QCOMPARE(QString::fromStdString(amfSpec.obsEncoderId), QStringLiteral("av1_texture_amf"));
    QCOMPARE(amfSpec.bFrames, 0);
    QCOMPARE(amfSpec.vbaq, false);

    EncoderCapabilities qsvCaps;
    qsvCaps.qsvH264 = true;
    qsvCaps.qsvHevc = true;
    const auto qsvSpec = WindowsObsBackend::selectEncoder(cfg, qsvCaps);
    QCOMPARE(QString::fromStdString(qsvSpec.familyLabel), QStringLiteral("QSV"));
    QCOMPARE(QString::fromStdString(qsvSpec.obsEncoderId), QStringLiteral("obs_qsv11_hevc"));
    QCOMPARE(qsvSpec.qsvLookaheadDepth, 0);

    cfg.encoderPreference = EncoderPreference::CpuX264;
    const auto cpuSpec = WindowsObsBackend::selectEncoder(cfg, nvCaps);
    QCOMPARE(QString::fromStdString(cpuSpec.obsEncoderId), QStringLiteral("obs_x264"));
    QCOMPARE(cpuSpec.isHardware, false);
    QCOMPARE(cpuSpec.bFrames, 0);
    QCOMPARE(cpuSpec.x264Lookahead, 0);
}

void TestCapture::testDynamicResolutionsAndHybridMp4Specs()
{
    CaptureConfig cfg;
    cfg.outputDirectory = "/tmp/FragmanOut";
    cfg.subfolderByGame = true;
    cfg.useHybridMp4 = true;
    cfg.lowVramOptimization = true;
    cfg.hdrEnabled = false;

    const auto ultrawide = WindowsObsBackend::buildVideoSpec(cfg, 3440, 1440);
    QCOMPARE(ultrawide.baseWidth, 3440U);
    QCOMPARE(ultrawide.baseHeight, 1440U);
    QCOMPARE(ultrawide.outputWidth, 3440U);
    QCOMPARE(ultrawide.outputHeight, 1440U);
    QCOMPARE(ultrawide.oneToOneCanvas, true);
    QCOMPARE(QString::fromStdString(ultrawide.pixelFormat), QStringLiteral("NV12"));

    const auto superWide = WindowsObsBackend::buildVideoSpec(cfg, 5120, 1440);
    QCOMPARE(superWide.baseWidth, 5120U);
    QCOMPARE(superWide.baseHeight, 1440U);

    const auto portrait = WindowsObsBackend::buildVideoSpec(cfg, 1080, 1920);
    QCOMPARE(portrait.baseWidth, 1080U);
    QCOMPARE(portrait.baseHeight, 1920U);

    const auto oddAligned = WindowsObsBackend::buildVideoSpec(cfg, 1365, 767);
    QCOMPARE(oddAligned.baseWidth, 1364U);
    QCOMPARE(oddAligned.baseHeight, 766U);

    cfg.hdrEnabled = true;
    const auto hdrSpec = WindowsObsBackend::buildVideoSpec(cfg, 3840, 2160);
    QCOMPARE(QString::fromStdString(hdrSpec.pixelFormat), QStringLiteral("P010"));
    QCOMPARE(QString::fromStdString(hdrSpec.colorSpace), QStringLiteral("2100_PQ"));

    cfg.hdrEnabled = false;
    cfg.outputResolution = OutputResolution::P720;
    const auto scaled720 = WindowsObsBackend::buildVideoSpec(cfg, 1920, 1080);
    QCOMPARE(scaled720.baseWidth, 1920U);
    QCOMPARE(scaled720.baseHeight, 1080U);
    QCOMPARE(scaled720.outputWidth, 1280U);
    QCOMPARE(scaled720.outputHeight, 720U);
    QCOMPARE(scaled720.oneToOneCanvas, false);

    cfg.outputResolution = OutputResolution::P1080;
    const auto scaled1080From1440 = WindowsObsBackend::buildVideoSpec(cfg, 2560, 1440);
    QCOMPARE(scaled1080From1440.outputWidth, 1920U);
    QCOMPARE(scaled1080From1440.outputHeight, 1080U);
    QCOMPARE(scaled1080From1440.oneToOneCanvas, false);

    const auto stay1080 = WindowsObsBackend::buildVideoSpec(cfg, 1920, 1080);
    QCOMPARE(stay1080.outputWidth, 1920U);
    QCOMPARE(stay1080.outputHeight, 1080U);
    QCOMPARE(stay1080.oneToOneCanvas, true);
    cfg.outputResolution = OutputResolution::Native;

    QCOMPARE(WindowsObsBackend::computeTargetVideoBitrateKbps(0, 45, 3, 192), 0);
    const int kbps10 = WindowsObsBackend::computeTargetVideoBitrateKbps(10, 45, 3, 96);
    const int kbps20 = WindowsObsBackend::computeTargetVideoBitrateKbps(20, 45, 3, 128);
    const int kbps50 = WindowsObsBackend::computeTargetVideoBitrateKbps(50, 45, 3, 128);
    QVERIFY(kbps10 >= 1000 && kbps10 <= 1500);
    QVERIFY(kbps20 > kbps10 && kbps20 <= 3000);
    QVERIFY(kbps50 > kbps20 && kbps50 <= 8000);

    QCOMPARE(WindowsObsBackend::computeAudioTrackMask(cfg), 0x0FU);
    cfg.audioTracks[3].enabled = false;
    QCOMPARE(WindowsObsBackend::computeAudioTrackMask(cfg), 0x07U);
    cfg.audioTracks[3].enabled = true;

    const auto replaySpec = WindowsObsBackend::buildReplaySpec(cfg, 45, 768);
    {
        const CaptureConfig running;
        CaptureConfig wanted = running;
        QVERIFY(!obs_common::onlyReplayDiffers(running, wanted));
        wanted.replayDurationSec = 120;
        wanted.outputDirectory = "/tmp/Other";
        wanted.audioTracks[2].gainDb = -6.0;
        QVERIFY(obs_common::onlyReplayDiffers(running, wanted));
        wanted.targetClipSizeMb = 50;
        QVERIFY(!obs_common::onlyReplayDiffers(running, wanted));
        CaptureConfig limited = running;
        limited.targetClipSizeMb = 50;
        QVERIFY(!obs_common::onlyReplayDiffers(limited, wanted));
        wanted.targetClipSizeMb = 0;
        wanted.fps = 30;
        QVERIFY(!obs_common::onlyReplayDiffers(running, wanted));

        QCOMPARE(obs_common::bestReplay({60000, 120000}, 60000), std::size_t(0));
        QCOMPARE(obs_common::bestReplay({4000, 4000, 30000, 60000}, 60000), std::size_t(3));
        QCOMPARE(obs_common::bestReplay({4000, 4000, 30000, 45000}, 30000), std::size_t(2));
        QCOMPARE(obs_common::bestReplay({4000, 4000, 30000}, 60000), std::size_t(2));
    }
    QCOMPARE(replaySpec.extraTimeSec, cfg.targetClipSizeMb > 0 ? 0 : 2);
    QCOMPARE(QString::fromStdString(replaySpec.obsOutputId), QStringLiteral("replay_buffer"));
    QCOMPARE(QString::fromStdString(replaySpec.containerFormat), QStringLiteral("hybrid_mp4"));
    QCOMPARE(replaySpec.maxTimeSec, 45);
    QCOMPARE(replaySpec.maxRamMb, 768);
    QCOMPARE(replaySpec.audioTrackMask, 0x0FU);

    const QString outPath = QDir::fromNativeSeparators(QString::fromStdString(
        WindowsObsBackend::buildOutputFilePath(cfg, "Tom Clancy: 100%", "2026-12-10_23-00-00")));
    QVERIFY(outPath.endsWith(QStringLiteral("/Tom Clancy_ 100%/Tom Clancy_ 100__2026-12-10_23-00-00.mp4")));
    const QString noGame = QDir::fromNativeSeparators(QString::fromStdString(
        WindowsObsBackend::buildOutputFilePath(cfg, "", "2026-12-10_23-00-00")));
    QVERIFY(noGame.endsWith(QStringLiteral("/Fragman_2026-12-10_23-00-00.mp4")));
    QVERIFY(!noGame.contains(QStringLiteral("/Fragman/")));
}

void TestCapture::testGameCaptureTwoSecondFallback()
{
    QCOMPARE(WindowsObsBackend::evaluateGameCaptureFallback(0, false), false);
    QCOMPARE(WindowsObsBackend::evaluateGameCaptureFallback(1999, false), false);
    QCOMPARE(WindowsObsBackend::evaluateGameCaptureFallback(2000, false), true);
    QCOMPARE(WindowsObsBackend::evaluateGameCaptureFallback(2500, true), false);

    QVERIFY(WindowsObsBackend::isNonGameProcess("explorer.exe"));
    QVERIFY(WindowsObsBackend::isNonGameProcess("C:\\Windows\\explorer.exe"));
    QVERIFY(WindowsObsBackend::isNonGameProcess("chrome.exe"));
    QVERIFY(WindowsObsBackend::isNonGameProcess("Fragman.exe"));
    QVERIFY(WindowsObsBackend::isNonGameProcess("vlc.exe"));
    QVERIFY(WindowsObsBackend::isNonGameProcess("Spotify.exe"));
    QVERIFY(!WindowsObsBackend::isNonGameProcess("RustClient.exe"));
    QVERIFY(!WindowsObsBackend::isNonGameProcess("League of Legends.exe"));
    QVERIFY(!WindowsObsBackend::isNonGameProcess("VALORANT-Win64-Shipping.exe"));
}

void TestCapture::testHotkeyManagerParsingConflictsAndPersistence()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString cfgPath = tempDir.filePath(QStringLiteral("config.json"));

    {
        ConfigManager cfg(cfgPath);
        QVERIFY(cfg.load());

        HotkeyManager hm(&cfg);
        QVERIFY(hm.initialize(false));
        QCOMPARE(hm.conflictCount(), 0);
        QCOMPARE(hm.bindingSequence(HotkeyManager::HotkeyAction::CaptureRegion), QStringLiteral("Alt+Shift+S"));

        QVERIFY(hm.setBinding(HotkeyManager::HotkeyAction::SaveReplay, QStringLiteral("ctrl+XButton1")));
        QCOMPARE(hm.bindingSequence(HotkeyManager::HotkeyAction::SaveReplay), QStringLiteral("Ctrl+Mouse4"));
        QVERIFY(hm.binding(HotkeyManager::HotkeyAction::SaveReplay).isMouseButton);

        const auto prt = HotkeyManager::parseSequence(
            HotkeyManager::HotkeyAction::CaptureFullscreen, QStringLiteral("captureFullscreen"), QStringLiteral("PrtSc"));
        QVERIFY(prt.valid);
        QCOMPARE(prt.sequence, QStringLiteral("Print"));
        QCOMPARE(prt.virtualKey, 0x2CU);

        QVERIFY(HotkeyManager::parseSequence(
            HotkeyManager::HotkeyAction::CaptureFullscreen, QStringLiteral("captureFullscreen"), QStringLiteral("PrintScreen")).sequence == QStringLiteral("Print"));
        QVERIFY(HotkeyManager::parseSequence(
            HotkeyManager::HotkeyAction::CaptureFullscreen, QStringLiteral("captureFullscreen"), QStringLiteral("SysReq")).sequence == QStringLiteral("Print"));
        QCOMPARE(HotkeyManager::parseSequence(
            HotkeyManager::HotkeyAction::CaptureFullscreen, QStringLiteral("captureFullscreen"), QStringLiteral("ctrl+shift+prtsc")).sequence,
            QStringLiteral("Ctrl+Shift+Print"));

        const auto m3 = HotkeyManager::parseSequence(
            HotkeyManager::HotkeyAction::ToggleReplay, QStringLiteral("toggleReplay"), QStringLiteral("MiddleButton"));
        QVERIFY(m3.valid);
        QVERIFY(m3.isMouseButton);
        QCOMPARE(m3.sequence, QStringLiteral("Mouse3"));

        const auto numAdd = HotkeyManager::parseSequence(
            HotkeyManager::HotkeyAction::ToggleReplay, QStringLiteral("toggleReplay"), QStringLiteral("Ctrl+NumpadAdd"));
        QVERIFY(numAdd.valid);
        QCOMPARE(numAdd.sequence, QStringLiteral("Ctrl+NumAdd"));
        QCOMPARE(HotkeyManager::formatDisplaySequence(numAdd), QStringLiteral("Ctrl+Num+"));

        for (int d = 0; d <= 9; ++d) {
            const auto numDigit = HotkeyManager::parseSequence(
                HotkeyManager::HotkeyAction::ToggleReplay, QStringLiteral("toggleReplay"), QStringLiteral("Num%1").arg(d));
            QVERIFY(numDigit.valid);
            QCOMPARE(numDigit.virtualKey, static_cast<quint32>(0x60 + d));
        }

        for (const QString& extraToken : {
                 QStringLiteral("NumSub"),
                 QStringLiteral("NumMul"),
                 QStringLiteral("NumDiv"),
                 QStringLiteral("NumDec"),
                 QStringLiteral("Backspace"),
                 QStringLiteral("Pause"),
                 QStringLiteral("CapsLock"),
                 QStringLiteral("ScrollLock"),
                 QStringLiteral("NumLock"),
                 QStringLiteral("Oem102"),
                 QStringLiteral("BracketLeft"),
                 QStringLiteral("Minus"),
                 QStringLiteral("Equals"),
                 QStringLiteral("+"),
                 QStringLiteral("VK_B3")}) {
            const auto parsedExtra = HotkeyManager::parseSequence(
                HotkeyManager::HotkeyAction::ToggleRecording, QStringLiteral("toggleRecording"), extraToken);
            QVERIFY2(parsedExtra.valid, qPrintable(extraToken));
        }

        QCOMPARE(HotkeyManager::sequenceFromWin32Key(HotkeyManager::ModCtrl, 0x2CU, false), QStringLiteral("Ctrl+Print"));
        QCOMPARE(HotkeyManager::sequenceFromWin32Key(HotkeyManager::ModNone, 0x1000U, true), QStringLiteral("Mouse3"));

        QSignalSpy captureSpy(&hm, &HotkeyManager::captureStateChanged);
        QVERIFY(!hm.isCapturing());
        hm.beginCapture(HotkeyManager::HotkeyAction::CaptureFullscreen);
        QVERIFY(hm.isCapturing());
        QCOMPARE(hm.captureAction(), HotkeyManager::HotkeyAction::CaptureFullscreen);
        QCOMPARE(captureSpy.count(), 1);
        hm.cancelCapture();
        QVERIFY(!hm.isCapturing());
        QCOMPARE(captureSpy.count(), 2);
        hm.beginCapture(HotkeyManager::HotkeyAction::CaptureFullscreen);
        QVERIFY(hm.isCapturing());
        QVERIFY(hm.setBinding(HotkeyManager::HotkeyAction::CaptureFullscreen, QStringLiteral("Print")));
        QVERIFY(!hm.isCapturing());
        QCOMPARE(hm.bindingSequence(HotkeyManager::HotkeyAction::CaptureFullscreen), QStringLiteral("Print"));

        QVERIFY(hm.setBinding(HotkeyManager::HotkeyAction::AddBookmark, QStringLiteral("shift+alt+s")));
        QVERIFY(hm.hasConflict(HotkeyManager::HotkeyAction::CaptureRegion));
        QVERIFY(hm.hasConflict(HotkeyManager::HotkeyAction::AddBookmark));
        QCOMPARE(hm.conflictCount(), 2);

        QVERIFY(hm.setBinding(HotkeyManager::HotkeyAction::AddBookmark, QStringLiteral("Mouse5")));
        QCOMPARE(hm.conflictCount(), 0);

        // The long save sits next to the normal one, and clearing it survives a restart.
        QCOMPARE(hm.bindingSequence(HotkeyManager::HotkeyAction::SaveLongReplay), QStringLiteral("Alt+Shift+Insert"));
        QVERIFY(cfg.toCaptureConfig().longReplay);
        hm.beginCapture(HotkeyManager::HotkeyAction::SaveLongReplay);
        QVERIFY(hm.clearBinding(HotkeyManager::HotkeyAction::SaveLongReplay));
        QVERIFY(!hm.isCapturing());
        QVERIFY(!cfg.toCaptureConfig().longReplay);
        hm.loadFromConfig();
        QVERIFY(hm.bindingSequence(HotkeyManager::HotkeyAction::SaveLongReplay).isEmpty());

        QSignalSpy spy(&hm, &HotkeyManager::actionTriggered);
        hm.triggerAction(HotkeyManager::HotkeyAction::SaveReplay);
        QCOMPARE(spy.count(), 1);
    }

    {
        using Action = HotkeyManager::HotkeyAction;
        ConfigManager cfg(tempDir.filePath(QStringLiteral("reset.json")));
        QVERIFY(cfg.load());
        HotkeyManager hm(&cfg);
        QVERIFY(hm.initialize(false));
        for (int i = 0; i < HotkeyManager::kActionCount; ++i) {
            QVERIFY(!hm.isCustomized(static_cast<Action>(i)));
        }
        // Two actions that traded their keys, and one without any.
        QVERIFY(hm.setBinding(Action::ToggleReplay, QStringLiteral("Alt+PageDown")));
        QVERIFY(hm.setBinding(Action::ToggleRecording, QStringLiteral("Alt+PageUp")));
        QVERIFY(hm.clearBinding(Action::AddBookmark));
        QVERIFY(hm.setBinding(Action::SaveReplay, QStringLiteral("Insert")));
        QVERIFY(hm.isCustomized(Action::AddBookmark));

        QVERIFY(hm.resetBinding(Action::AddBookmark));
        QCOMPARE(hm.bindingSequence(Action::AddBookmark), QStringLiteral("Alt+B"));
        QVERIFY(!hm.isCustomized(Action::AddBookmark));
        QVERIFY(hm.isCustomized(Action::ToggleReplay));
        QVERIFY(hm.resetBinding(Action::SaveLongReplay));
        QCOMPARE(hm.bindingSequence(Action::SaveLongReplay), QStringLiteral("Alt+Shift+Insert"));

        QSignalSpy changes(&hm, &HotkeyManager::bindingsChanged);
        hm.resetBindings();
        QCOMPARE(changes.count(), 1);
        QCOMPARE(hm.conflictCount(), 0);
        for (int i = 0; i < HotkeyManager::kActionCount; ++i) {
            const auto action = static_cast<Action>(i);
            QCOMPARE(hm.bindingSequence(action), HotkeyManager::defaultSequence(action));
            QVERIFY(!hm.isCustomized(action));
        }
        QCOMPARE(cfg.value(QStringLiteral("hotkeys"), QStringLiteral("toggleReplay"), QString()).toString(), QStringLiteral("Alt+PageUp"));
    }

    // Defaults of 0.2.1 move to the new keys, keys that were chosen stay.
    {
        using Action = HotkeyManager::HotkeyAction;
        const auto writeConfig = [&tempDir](const QString& name, const QByteArray& json) {
            const QString path = tempDir.filePath(name);
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(json) == json.size() ? path : QString();
        };
        ConfigManager old(writeConfig(QStringLiteral("old.json"), R"({"hotkeys":{"saveReplay":"Alt+F10","saveLongReplay":"Alt+Shift+F10",
            "toggleReplay":"Alt+F9","toggleRecording":"Alt+F8","captureFullscreen":"Ctrl+Shift+Print","captureRegion":"Ctrl+Shift+S",
            "editScreenshot":"Ctrl+Shift+E","addBookmark":"Alt+B"}})"));
        QVERIFY(old.load());
        HotkeyManager moved(&old);
        QVERIFY(moved.initialize(false));
        for (int i = 0; i < HotkeyManager::kActionCount; ++i) {
            const auto action = static_cast<Action>(i);
            QCOMPARE(moved.bindingSequence(action), HotkeyManager::defaultSequence(action));
            QCOMPARE(old.value(QStringLiteral("hotkeys"), HotkeyManager::configKeyForAction(action)).toString(),
                     HotkeyManager::defaultSequence(action));
        }
        // An old default that is chosen again is kept.
        QVERIFY(moved.setBinding(Action::SaveReplay, QStringLiteral("Alt+F10")));
        moved.loadFromConfig();
        QCOMPARE(moved.bindingSequence(Action::SaveReplay), QStringLiteral("Alt+F10"));

        ConfigManager own(writeConfig(QStringLiteral("own.json"), R"({"hotkeys":{"saveReplay":"Insert","saveLongReplay":"Shift+Insert",
            "toggleReplay":"Alt+F9","toggleRecording":"Alt+PageUp","captureRegion":"","addBookmark":"Period"}})"));
        QVERIFY(own.load());
        HotkeyManager kept(&own);
        QVERIFY(kept.initialize(false));
        QCOMPARE(kept.bindingSequence(Action::SaveReplay), QStringLiteral("Insert"));
        QCOMPARE(kept.bindingSequence(Action::SaveLongReplay), QStringLiteral("Alt+Shift+Insert"));
        QCOMPARE(kept.bindingSequence(Action::ToggleReplay), QStringLiteral("Alt+F9"));
        QCOMPARE(kept.bindingSequence(Action::ToggleRecording), QStringLiteral("Alt+PageUp"));
        QVERIFY(kept.bindingSequence(Action::CaptureRegion).isEmpty());
        QCOMPARE(kept.bindingSequence(Action::AddBookmark), QStringLiteral("Period"));
        QCOMPARE(kept.conflictCount(), 0);
    }

    {
        ConfigManager reloaded(cfgPath);
        QVERIFY(reloaded.load());
        HotkeyManager hm2(&reloaded);
        QVERIFY(hm2.initialize(false));
        QCOMPARE(hm2.bindingSequence(HotkeyManager::HotkeyAction::SaveReplay), QStringLiteral("Ctrl+Mouse4"));
        QCOMPARE(hm2.bindingSequence(HotkeyManager::HotkeyAction::AddBookmark), QStringLiteral("Mouse5"));
    }
}

void TestCapture::testWatchdogSelfHealingAndIdleZeroVram()
{
    MockCaptureBackend backend;
    CaptureConfig cfg;
    QVERIFY(backend.initialize(cfg));

    Watchdog watchdog(&backend, 40);
    watchdog.start();

    backend.audioSources.push_back({"out_hdmi", "HDMI Audio", false, false, false, true});
    watchdog.notifyDisplayOrPowerChange();
    watchdog.checkNow();
    QCOMPARE(backend.recoverCalls, 0);
    QCOMPARE(backend.audioEnumCalls, 0);
    QCOMPARE(watchdog.recoveryCount(), 0);

    QVERIFY(backend.armReplay(60, 1024));
    backend.healthState = CaptureHealth::DeviceLost;
    watchdog.checkNow();
    QCOMPARE(backend.recoverCalls, 1);
    QCOMPARE(watchdog.recoveryCount(), 1);
    QVERIFY(watchdog.isHealthy());

    QTest::qWait(30);
    backend.frameCounter = 42;
    watchdog.checkNow();
    QTest::qWait(30);
    watchdog.checkNow();
    QTest::qWait(30);
    watchdog.checkNow();
    QVERIFY(backend.recoverCalls >= 2);

    QTest::qWait(30);
    backend.audioSources.pop_back();
    watchdog.checkNow();
    QVERIFY(backend.recoverCalls >= 3);

    watchdog.stop();
    const int beforeLoopbackRecovers = backend.recoverCalls;
    backend.frameCounter += 60;
    backend.audioSources.push_back(
        {"Rust:UnityWndClass:RustClient.exe", "RustClient.exe — Rust", false, true, false, true});
    watchdog.checkNow();
    QCOMPARE(backend.recoverCalls, beforeLoopbackRecovers);

    backend.frameCounter += 60;
    backend.audioSources.pop_back();
    watchdog.checkNow();
    QCOMPARE(backend.recoverCalls, beforeLoopbackRecovers);
}

void TestCapture::testAppCoreCaptureLifecycleAndUiTeardown()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    auto mock = std::make_shared<MockCaptureBackend>();
    AppCore::Options opts;
    qint64 freeBytes = 100LL * 1024 * 1024 * 1024;
    opts.gameWatchIntervalMs = 20;
    opts.freeBytes = [&freeBytes](const QString&) { return freeBytes; };
    opts.instanceKey = QStringLiteral("Fragman_Test_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    opts.watchdogIntervalMs = 5000;
    opts.customBackend = mock;

    AppCore core(opts);
    QVERIFY(core.initialize());
    QVERIFY(core.backendAvailable());
    QCOMPARE(core.statusKind(), QStringLiteral("ready"));
    QCOMPARE(core.statusText(), QStringLiteral("Ready"));
    QVERIFY(core.detectedEncoders().contains(QStringLiteral("NVENC")));
    QVERIFY(core.detectedEncoders().contains(QStringLiteral("x264")));

    core.hotkeyManager()->triggerAction(HotkeyManager::HotkeyAction::ToggleReplay);
    QVERIFY(core.replayArmed());
    QCOMPARE(core.statusKind(), QStringLiteral("armed"));
    QCOMPARE(core.statusText(), QStringLiteral("Instant Replay"));

    core.hotkeyManager()->triggerAction(HotkeyManager::HotkeyAction::SaveReplay);
    QCOMPARE(mock->saveReplayCalls, 1);
    QCOMPARE(mock->gameName, std::string("Mock Game"));
    // On the desktop the clip still belongs to the game it shows.
    QTest::qWait(100);
    mock->activeWindowIsGame = false;
    QVERIFY(core.saveReplayClip());
    QCOMPARE(mock->gameName, std::string("Mock Game"));
    core.setReplayDurationSec(5);
    QTest::qWait(5300);
    QVERIFY(core.saveReplayClip());
    QCOMPARE(mock->gameName, std::string());
    mock->activeWindowIsGame = true;

    core.openWindow();
    QVERIFY(core.isWindowOpen());
    QPointer<QQmlApplicationEngine> enginePtr(core.qmlEngine());
    QPointer<QQuickWindow> windowPtr(core.mainWindow());

    if (qEnvironmentVariableIsSet("FRAGMAN_CAPTURE_PREVIEW_DIR")) {
        const QString previewDir = qEnvironmentVariable("FRAGMAN_CAPTURE_PREVIEW_DIR");
        core.mainWindow()->setProperty("activeTab", 1);
        QCoreApplication::processEvents();
        QTest::qWait(100);
        const QImage captureSnap = core.mainWindow()->grabWindow();
        QVERIFY(!captureSnap.isNull());
        QVERIFY(captureSnap.save(previewDir + QStringLiteral("/capture_view.png")));

        core.mainWindow()->setProperty("activeTab", 2);
        QCoreApplication::processEvents();
        QTest::qWait(100);
        const QImage settingsSnap = core.mainWindow()->grabWindow();
        QVERIFY(!settingsSnap.isNull());
        QVERIFY(settingsSnap.save(previewDir + QStringLiteral("/settings_view.png")));
    }

    QVERIFY(core.hasHardwareEncoder());
    QCOMPARE(core.primaryGpuEncoderLabel(), QStringLiteral("NVENC"));
    QCOMPARE(core.supportedCodecs(), (QStringList{QStringLiteral("h264"), QStringLiteral("hevc")}));

    core.setReplayDurationSec(45);
    core.setReplayMaxRamMb(2048);
    QCOMPARE(core.configManager()->replayDurationSec(), 45);
    QCOMPARE(core.configManager()->replayMaxRamMb(), 2048);
    QCOMPARE(mock->lastReplaySeconds, 45);
    QCOMPARE(mock->lastReplayMaxRamMb, 2048);

    core.setEncoderPreference(QStringLiteral("x264"));
    QCOMPARE(core.configManager()->encoderPreference(), QStringLiteral("x264"));
    QCOMPARE(core.supportedCodecs(), (QStringList{QStringLiteral("h264")}));

    core.setEncoderPreference(QStringLiteral("auto_gpu"));
    core.setVideoCodec(QStringLiteral("hevc"));
    QCOMPARE(core.configManager()->videoCodec(), QStringLiteral("hevc"));

    core.setAudioTrackEnabled(3, true);
    QCOMPARE(core.configManager()->audioTracks().at(3).toMap().value(QStringLiteral("enabled")).toBool(), true);

    core.setCornerRadiusPreset(QStringLiteral("soft"));
    core.setSubfolderByGame(false);
    QCOMPARE(core.configManager()->cornerRadiusPreset(), QStringLiteral("soft"));
    QCOMPARE(core.configManager()->subfolderByGame(), false);

    QVERIFY(core.updateHotkey(static_cast<int>(HotkeyManager::HotkeyAction::SaveReplay), QStringLiteral("Mouse4")));
    QCOMPARE(core.saveReplayShortcut(), QStringLiteral("Mouse4"));

    core.hotkeyManager()->triggerAction(HotkeyManager::HotkeyAction::ToggleRecording);
    QVERIFY(core.recordingActive());
    QCOMPARE(core.statusKind(), QStringLiteral("recording"));
    QCOMPARE(core.statusText(), QStringLiteral("Recording"));

    core.requestUiTeardown();
    QTRY_VERIFY_WITH_TIMEOUT(enginePtr.isNull() && windowPtr.isNull(), 3000);
    QVERIFY(!core.isWindowOpen());
    QVERIFY(core.replayArmed());
    QVERIFY(core.recordingActive());

    freeBytes = 100LL * 1024 * 1024;
    QVERIFY(!core.saveReplayClip());
    QVERIFY(core.toggleRecording());
    QVERIFY(!core.toggleRecording());
    QVERIFY(!core.recordingActive());
    QVERIFY(core.toggleReplayArm());
    QVERIFY(!core.replayArmed());
    QVERIFY(!core.recordingActive());
    QCOMPARE(core.statusKind(), QStringLiteral("ready"));
    QCOMPARE(core.statusText(), QStringLiteral("Ready"));
}

void TestCapture::testProgramsGoToTheirOwnTrack()
{
    using audio_routing::ProgramAudio;
    using audio_routing::roleForProgram;
    constexpr auto kGame = AudioTrackRole::Game;
    constexpr auto kChat = AudioTrackRole::Chat;
    constexpr auto kSystem = AudioTrackRole::System;

    QVERIFY(roleForProgram("C:\\Users\\a\\AppData\\Local\\Discord\\app-1.0\\Discord.exe") == kChat);
    QVERIFY(roleForProgram("C:\\Program Files\\Mozilla Firefox\\firefox.exe") == kSystem);
    QVERIFY(roleForProgram("C:\\Windows\\System32\\svchost.exe") == kSystem);
    QVERIFY(roleForProgram("C:\\Users\\a\\AppData\\Local\\Programs\\notes\\notes.exe") == kSystem);
    QVERIFY(roleForProgram("D:\\SteamLibrary\\steamapps\\common\\ELDEN RING\\Game\\eldenring.exe") == kGame);
    QVERIFY(roleForProgram("VALORANT-Win64-Shipping.exe") == kGame);
    QVERIFY(!roleForProgram("C:\\Apps\\Fragman.exe"));
    QVERIFY(!roleForProgram("C:\\Program Files (x86)\\VB\\Voicemeeter\\voicemeeter8x64.exe"));
    QVERIFY(!roleForProgram(""));

    QVERIFY(roleForProgram("/usr/lib/firefox/firefox") == kSystem);
    QVERIFY(roleForProgram("/opt/zen-browser-bin/zen-bin") == kSystem);
    QVERIFY(roleForProgram("/usr/bin/some-player") == kSystem);
    QVERIFY(roleForProgram("/usr/bin/retroarch") == kGame);
    QVERIFY(roleForProgram("/home/a/.local/share/Steam/steamapps/common/dota 2 beta/game/bin/linuxsteamrt64/dota2") == kGame);
    QVERIFY(roleForProgram("discord-phoenix") == kChat);

    const auto stream = [](const char* name, const char* binary, const char* executable, const char* sandbox = "") {
        const auto program = audio_routing::programOfStream({name, binary, executable, sandbox});
        return program ? std::make_pair(program->name, program->role) : std::make_pair(std::string(), AudioTrackRole::Microphone);
    };
    QVERIFY(stream("Discord", "discord-phoenix", "/home/a/Apps/discord-phoenix") == std::make_pair(std::string("Discord"), kChat));
    QVERIFY(stream("Spotify", "spotify", "/opt/spotify/spotify") == std::make_pair(std::string("Spotify"), kSystem));
    QVERIFY(stream("eldenring.exe", "wine64-preloader", "/home/a/Proton/files/bin/wine64-preloader") ==
            std::make_pair(std::string("eldenring.exe"), kGame));
    QVERIFY(stream("PipeWire ALSA [cs2]", "cs2", "/home/a/steamapps/common/cs2") == std::make_pair(std::string("cs2"), kGame));
    QVERIFY(stream("SDL Application", "hl2_linux", "") == std::make_pair(std::string("hl2_linux"), kGame));
    QVERIFY(stream("java", "java", "/usr/lib/jvm/java-21/bin/java") == std::make_pair(std::string("java"), kGame));
    QVERIFY(stream("VLC media player (LibVLC 3.0.21)", "vlc", "/usr/bin/vlc") ==
            std::make_pair(std::string("VLC media player"), kSystem));
    // Another process has the id that the sandbox reported.
    QVERIFY(stream("Tube", "tube", "/usr/bin/bash", "org.example.Tube") == std::make_pair(std::string("Tube"), kSystem));
    QVERIFY(stream("Hades", "Hades", "/usr/bin/bash", "com.valvesoftware.Steam") == std::make_pair(std::string("Hades"), kGame));
    QVERIFY(stream("easyeffects", "easyeffects", "/usr/bin/easyeffects").first.empty());
    QVERIFY(stream("Fragman", "Fragman", "").first.empty());
    QVERIFY(stream("", "", "").first.empty());

    // 1 explorer started 2 Discord (which plays through 3) and 4 Steam, which started 5 a game with a helper 6.
    const std::unordered_map<std::uint32_t, std::uint32_t> parents{{2, 1}, {3, 2}, {4, 1}, {5, 4}, {6, 5}, {1, 0}};
    const std::vector<ProgramAudio> all{{1, kSystem}, {2, kChat}, {3, kChat}, {4, kSystem}, {5, kGame}, {6, kGame}};
    QVERIFY(audio_routing::withoutOverlaps(all, parents) == (std::vector<ProgramAudio>{{2, kChat}, {5, kGame}}));
    QVERIFY(audio_routing::withoutOverlaps({{4, kSystem}, {3, kChat}}, parents) ==
            (std::vector<ProgramAudio>{{4, kSystem}, {3, kChat}}));
    // A loop in the parents ends.
    QVERIFY(audio_routing::withoutOverlaps({{7, kGame}, {9, kChat}}, {{7, 8}, {8, 7}}).size() == 2);
}

void TestCapture::testProgramsShareTheMixesOfATrack()
{
    audio_routing::MixShare share({4, 5}, 1000);
    QCOMPARE(share.mixFor("spotify.exe", 0), 4U);
    QCOMPARE(share.mixFor("firefox.exe", 100), 5U);
    QCOMPARE(share.mixFor("spotify.exe", 200), 4U);
    // Nothing is free, so the last one is shared.
    QCOMPARE(share.mixFor("vlc.exe", 300), 5U);
    // Spotify was quiet for long enough to give its mix away.
    QCOMPARE(share.mixFor("firefox.exe", 1250), 5U);
    QCOMPARE(share.mixFor("steam.exe", 1300), 4U);
    QCOMPARE(share.mixFor("spotify.exe", 1400), 5U);

    audio_history::setTracks({"System Audio", "System Audio 2"});
    audio_history::heard("System Audio", "firefox.exe", 1000);
    audio_history::heard("System Audio", "spotify.exe", 1500);
    audio_history::heard("System Audio", "spotify.exe", 3500);
    const auto heard = audio_history::between(1000, 5000);
    QCOMPARE(heard.size(), std::size_t(2));
    QVERIFY(heard.at("System Audio") == (std::vector<std::string>{"spotify.exe", "firefox.exe"}));
    QVERIFY(heard.at("System Audio 2").empty());
    QVERIFY(audio_history::between(4000, 5000).at("System Audio").empty());
    audio_history::setTracks({});
}

void TestCapture::testMutingKeepsTheReplay()
{
    QTemporaryDir tempDir;
    auto mock = std::make_shared<MockCaptureBackend>();
    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Mute_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    opts.watchdogIntervalMs = 5000;
    opts.customBackend = mock;
    AppCore core(opts);
    QVERIFY(core.initialize());
    core.toggleReplayArm();
    QTRY_VERIFY(core.replayArmed());

    mock->liveTracks = true;
    const int arms = mock->armCount;
    core.setAudioTrackEnabled(2, false);
    QTest::qWait(400);
    QCOMPARE(mock->armCount, arms);
    QCOMPARE(core.configManager()->audioTracks().at(2).toMap().value(QStringLiteral("enabled")).toBool(), false);
    QVERIFY(core.replayArmed());

    // A track the running capture does not have needs a fresh start.
    mock->liveTracks = false;
    core.setAudioTrackEnabled(2, true);
    QTRY_VERIFY(mock->armCount > arms);
}

void TestCapture::testAudioRoutingHelpersAndTrackConfig()
{
    QVERIFY(qAbs(WindowsObsBackend::gainDbToMultiplier(0.0) - 1.0f) < 0.001f);
    QVERIFY(qAbs(WindowsObsBackend::gainDbToMultiplier(-24.0) - 0.0630957f) < 0.001f);
    QVERIFY(qAbs(WindowsObsBackend::gainDbToMultiplier(12.0) - 3.98107f) < 0.01f);
    QVERIFY(qAbs(WindowsObsBackend::gainDbToMultiplier(40.0) - WindowsObsBackend::gainDbToMultiplier(12.0)) < 0.0001f);

    QCOMPARE(
        QString::fromStdString(WindowsObsBackend::formatWasapiProcessTarget("Chat:Room#1", "Win#Cls:2", "Discord.exe")),
        QStringLiteral("Chat#3ARoom#221:Win#22Cls#3A2:Discord.exe"));

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    auto mock = std::make_shared<MockCaptureBackend>();
    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Audio_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    opts.watchdogIntervalMs = 5000;
    opts.customBackend = mock;

    AppCore core(opts);
    QVERIFY(core.initialize());
    QCOMPARE(core.availableAudioSources().size(), 3);
    QCOMPARE(core.availableAudioSources().at(1).toMap().value(QStringLiteral("isProcessLoopback")).toBool(), true);

    core.setAudioTrackGainDb(1, -6.0);
    core.setAudioTrackSourceId(1, QStringLiteral("Discord:Chrome_WidgetWin_1:Discord.exe"));
    core.setStartMinimizedToTray(true);

    QCOMPARE(core.configManager()->audioTracks().at(1).toMap().value(QStringLiteral("gainDb")).toDouble(), -6.0);
    QCOMPARE(core.configManager()->audioTracks().at(1).toMap().value(QStringLiteral("sourceId")).toString(),
             QStringLiteral("Discord:Chrome_WidgetWin_1:Discord.exe"));
    QCOMPARE(core.configManager()->startMinimizedToTray(), true);

    const CaptureConfig liveCfg = core.configManager()->toCaptureConfig();
    QCOMPARE(liveCfg.audioTracks[1].gainDb, -6.0);
    QCOMPARE(QString::fromStdString(liveCfg.audioTracks[1].deviceOrProcessId),
             QStringLiteral("Discord:Chrome_WidgetWin_1:Discord.exe"));
}

void TestCapture::testGameSettingsFollowTheRunningGame()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    auto mock = std::make_shared<MockCaptureBackend>();
    mock->activeWindowIsGame = false;
    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Games_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    opts.customBackend = mock;

    AppCore core(opts);
    QVERIFY(core.initialize());
    // A new installation gets the introduction, not the news.
    QVERIFY(core.introPending());
    QVERIFY(!core.newsPending());
    core.finishIntro();
    QVERIFY(!core.introPending() && !core.newsPending());
    // After an update the news open by themselves unless that is switched off.
    const auto update = [&core]() { core.configManager()->setValue(QStringLiteral("general"), QStringLiteral("newsSeen"), 0); };
    update();
    QVERIFY(core.newsPending());
    core.setShowNews(false);
    update();
    QVERIFY(!core.newsPending());
    core.setShowNews(true);
    QVERIFY(!core.newsPending());

    ConfigManager* config = core.configManager();
    core.setReplayDurationSec(45);
    config->addGame(QStringLiteral("Mock Game"));
    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("replayDurationSec"), 120);
    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("fps"), 30);
    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("mic"), false);
    const auto micOn = [config]() { return config->toCaptureConfig().audioTracks[2].enabled; };
    QCOMPARE(config->currentReplaySec(), 45);
    QVERIFY(micOn());

    mock->activeWindowIsGame = true;
    QTRY_COMPARE_WITH_TIMEOUT(config->currentReplaySec(), 120, 4000);
    QCOMPARE(config->toCaptureConfig().fps, 30);
    QVERIFY(!micOn());
    QCOMPARE(config->replayDurationSec(), 45);

    // Volume and folder of the game, both back to the general ones once they are taken out.
    const QString general = config->outputDirectory();
    const QString folder = tempDir.filePath(QStringLiteral("only this game"));
    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("gameGain"), -6);
    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("folder"), folder);
    QCOMPARE(config->toCaptureConfig().audioTracks[0].gainDb, -6.0);
    QVERIFY(config->toCaptureConfig().audioTracks[0].enabled);
    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("gameSound"), false);
    QVERIFY(!config->toCaptureConfig().audioTracks[0].enabled);
    QCOMPARE(config->gameSettings().first().toMap().value(QStringLiteral("game")).toString(), QStringLiteral("Mock Game"));
    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("gameSound"), QVariant());
    QCOMPARE(QString::fromStdString(config->toCaptureConfig().outputDirectory), folder);
    QVERIFY(!config->toCaptureConfig().subfolderByGame);
    QCOMPARE(config->outputDirectory(), general);
    QCOMPARE(config->gameFolders(), QStringList{folder});
    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("gameGain"), QVariant());
    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("folder"), QVariant());
    QCOMPARE(config->toCaptureConfig().audioTracks[0].gainDb, 0.0);
    QCOMPARE(QString::fromStdString(config->toCaptureConfig().outputDirectory), general);

    // The general length does not matter to a game with its own and leaves the buffer alone.
    QTest::qWait(500);
    if (!mock->replayArmedState) {
        QVERIFY(core.toggleReplayArm());
    }
    const int armed = mock->armCount;
    core.setReplayDurationSec(60);
    core.setReplayDurationSec(45);
    QTest::qWait(500);
    QCOMPARE(mock->armCount, armed);
    QVERIFY(core.toggleReplayArm());

    // Switching to another window keeps them while the game runs.
    mock->activeProcessId = static_cast<unsigned long>(QCoreApplication::applicationPid());
    QTest::qWait(1500);
    mock->activeWindowIsGame = false;
    QTest::qWait(1500);
    QCOMPARE(config->currentReplaySec(), 120);

    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("replayDurationSec"), QVariant());
    QCOMPARE(config->currentReplaySec(), 45);
    QCOMPARE(config->gameSettings().size(), 1);

    // The end of a closed game can still be saved for as long as a clip is.
    config->setGameSetting(QStringLiteral("Mock Game"), QStringLiteral("replayDurationSec"), 5);
    mock->activeProcessId = 0;
    mock->activeWindowIsGame = true;
    QTest::qWait(1500);
    QVERIFY(core.toggleReplayArm());
    mock->activeWindowIsGame = false;
    QTest::qWait(3000);
    QCOMPARE(config->activeGame(), QStringLiteral("Mock Game"));
    QTRY_VERIFY_WITH_TIMEOUT(config->activeGame().isEmpty(), 6000);

    config->removeGame(QStringLiteral("Mock Game"));
    QVERIFY(micOn());
}

void TestCapture::testClipSavedDuringARecording()
{
    // A user name with letters outside ASCII is part of every path.
    QTemporaryDir tempDir(QDir::tempPath() + QStringLiteral("/\u00d6rnek-XXXXXX"));
    QVERIFY(tempDir.isValid());
    const auto writeFile = [&tempDir](const QString& name) {
        QFile file(tempDir.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write("video") > 0;
    };
    QVERIFY(writeFile(QStringLiteral("recording.mp4")));
    QVERIFY(writeFile(QStringLiteral("saved.mp4")));

    auto mock = std::make_shared<MockCaptureBackend>();
    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_During_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("app/config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("app/logs/fragman.log"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    opts.customBackend = mock;

    AppCore core(opts);
    QVERIFY(core.initialize());
    QVERIFY(QFileInfo::exists(opts.logFilePath));
    QVERIFY(core.configManager()->setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), tempDir.path()));
    QVERIFY(!core.saveReplayClip());
    QVERIFY(core.toggleReplayArm());

    mock->outputPath = tempDir.filePath(QStringLiteral("recording.mp4")).toStdString();
    QVERIFY(core.toggleRecording());
    mock->outputPath = tempDir.filePath(QStringLiteral("saved.mp4")).toStdString();
    QVERIFY(core.saveReplayClip());
    QVERIFY(core.toggleRecording());

    const auto gameOf = [&](const QString& name) {
        const auto item = core.database()->getByPath(tempDir.filePath(name));
        return item ? item->gameName : QString();
    };
    QTRY_COMPARE_WITH_TIMEOUT(gameOf(QStringLiteral("recording.mp4")), QStringLiteral("Mock Game"), 5000);
    QCOMPARE(gameOf(QStringLiteral("saved.mp4")), QStringLiteral("Mock Game"));
}

void TestCapture::testCaptureMethodAndMonitorSelection()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    auto mock = std::make_shared<MockCaptureBackend>();
    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_Mon_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    opts.watchdogIntervalMs = 5000;
    opts.customBackend = mock;

    AppCore core(opts);
    QVERIFY(core.initialize());
    QCOMPARE(core.availableMonitors().size(), 2);

    core.setCaptureMethod(QStringLiteral("game_capture"));
    core.setMonitorIndex(1);

    QCOMPARE(core.configManager()->captureMethod(), QStringLiteral("game_capture"));
    QCOMPARE(core.configManager()->monitorIndex(), 1);

    const CaptureConfig liveCfg = core.configManager()->toCaptureConfig();
    QCOMPARE(liveCfg.method, CaptureMethod::GameCaptureSignedHook);
    QCOMPARE(liveCfg.monitorIndex, 1);
}

void TestCapture::testReplayModeAlwaysAndAutoGame()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    auto mock = std::make_shared<MockCaptureBackend>();
    mock->activeWindowIsGame = false;

    AppCore::Options opts;
    opts.instanceKey = QStringLiteral("Fragman_ReplayMode_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.configFilePath = tempDir.filePath(QStringLiteral("config.json"));
    opts.logFilePath = tempDir.filePath(QStringLiteral("logs/fragman.log"));
    opts.enableTray = false;
    opts.enableNativeHotkeys = false;
    opts.enableNativeSystemIntegration = false;
    opts.scanLibraryOnStartup = false;
    opts.watchdogIntervalMs = 5000;
    opts.replayModePollIntervalMs = 100;
    opts.gameWatchIntervalMs = 50;
    opts.autoGameDisarmTicks = 3;
    opts.customBackend = mock;

    {
        AppCore core(opts);
        QVERIFY(core.initialize());
        QVERIFY(!core.replayArmed());

        core.setReplayMode(QStringLiteral("always"));
        QVERIFY(core.replayArmed());

        core.toggleReplayArm();
        QVERIFY(!core.replayArmed());
        core.setReplayMode(QStringLiteral("auto_game"));
        QVERIFY(!core.replayArmed());

        mock->activeWindowIsGame = true;
        QTRY_VERIFY_WITH_TIMEOUT(core.replayArmed(), 1500);

        mock->activeWindowIsGame = false;
        QTest::qWait(50);
        QVERIFY(core.replayArmed());
        QTRY_VERIFY_WITH_TIMEOUT(!core.replayArmed(), 2000);

        // Not allowed to share the screen: stays off for this game and asks again for the next one.
        mock->activeWindowIsGame = true;
        QTRY_VERIFY_WITH_TIMEOUT(core.replayArmed(), 1500);
        mock->refused = true;
        QTRY_VERIFY_WITH_TIMEOUT(!core.replayArmed(), 1500);
        QTest::qWait(300);
        QVERIFY(!core.replayArmed());
        mock->activeWindowIsGame = false;
        QTest::qWait(250);
        mock->activeWindowIsGame = true;
        QTRY_VERIFY_WITH_TIMEOUT(core.replayArmed(), 1500);
        mock->activeWindowIsGame = false;

        core.setReplayMode(QStringLiteral("always"));
        QVERIFY(core.replayArmed());
    }

    auto mock2 = std::make_shared<MockCaptureBackend>();
    opts.instanceKey = QStringLiteral("Fragman_ReplayBoot_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    opts.customBackend = mock2;
    AppCore bootCore(opts);
    QVERIFY(bootCore.initialize());
    QVERIFY(bootCore.replayArmed());
}

void TestCapture::testRecordingPathNeverOverwrites()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    CaptureConfig cfg;
    cfg.outputDirectory = dir.path().toStdString();
    cfg.subfolderByGame = false;
    const std::string stamp = "2026-01-02_03-04-05";
    const QString first = QString::fromStdString(obs_common::buildOutputFilePath(cfg, "game", stamp));
    QCOMPARE(QFileInfo(first).fileName(), QStringLiteral("game_2026-01-02_03-04-05.mp4"));
    QFile existing(first);
    QVERIFY(existing.open(QIODevice::WriteOnly));
    existing.close();
    const QString second = QString::fromStdString(obs_common::buildOutputFilePath(cfg, "game", stamp));
    QCOMPARE(QFileInfo(second).fileName(), QStringLiteral("game_2026-01-02_03-04-05_2.mp4"));
    // The file of the last clip may not be there yet.
    const QString third = QString::fromStdString(obs_common::buildOutputFilePath(cfg, "game", stamp, {first.toStdString(), second.toStdString()}));
    QCOMPARE(QFileInfo(third).fileName(), QStringLiteral("game_2026-01-02_03-04-05_3.mp4"));
}

void TestCapture::testScreenshotClipboardAndReentrancy()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ConfigManager cfg(dir.filePath(QStringLiteral("config.json")));
    QVERIFY(cfg.load());
    QVERIFY(cfg.setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), dir.path()));

    ScreenshotService service(&cfg);
    QImage frame(640, 360, QImage::Format_RGB32);
    frame.fill(QColor(10, 200, 30));
    ScreenshotService::CaptureResult nested;
    service.setFrameProvider([&]() {
        nested = service.captureFullscreen();
        return frame;
    });
    QSignalSpy captured(&service, &ScreenshotService::screenshotCaptured);

    const auto res = service.captureFullscreen();
    QVERIFY(res.ok);
    QVERIFY(!nested.ok);
    QVERIFY(nested.cancelled);
    QCOMPARE(captured.count(), 1);

    QVERIFY(QFile::remove(res.filePath));
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    QVERIFY(mime);
    QVERIFY(mime->hasImage());
    QVERIFY(mime->data(QStringLiteral("image/png")).startsWith("\x89PNG"));
    const QImage pasted = QGuiApplication::clipboard()->image();
    QCOMPARE(pasted.size(), frame.size());
    QCOMPARE(pasted.pixelColor(5, 5), QColor(10, 200, 30));
}

#ifdef __linux__
void TestCapture::testLinuxPluginAllowlistAndForbiddenList()
{
    QVERIFY(LinuxObsBackend::isPluginAllowed("linux-pipewire"));
    QVERIFY(LinuxObsBackend::isPluginAllowed("linux-pulseaudio"));
    QVERIFY(LinuxObsBackend::isPluginAllowed("linux-pipewire-audio"));
    QVERIFY(LinuxObsBackend::isPluginAllowed("linux-capture"));
    QVERIFY(LinuxObsBackend::isPluginAllowed("linux-vkcapture"));
    QVERIFY(LinuxObsBackend::isPluginAllowed("obs-ffmpeg"));
    QVERIFY(LinuxObsBackend::isPluginAllowed("obs-x264"));
    QVERIFY(LinuxObsBackend::isPluginAllowed("obs-nvenc"));
    QVERIFY(LinuxObsBackend::isPluginAllowed("obs-qsv11"));
    QVERIFY(LinuxObsBackend::isPluginAllowed("linux-pipewire.so"));
    QVERIFY(LinuxObsBackend::isPluginAllowed("obs-ffmpeg.so"));

    QVERIFY(!LinuxObsBackend::isPluginAllowed("obs-browser"));
    QVERIFY(!LinuxObsBackend::isPluginAllowed("obs-websocket"));
    QVERIFY(!LinuxObsBackend::isPluginAllowed("obs-vst"));
    QVERIFY(!LinuxObsBackend::isPluginAllowed("obs-transitions"));
    QVERIFY(!LinuxObsBackend::isPluginAllowed("decklink"));
    QVERIFY(!LinuxObsBackend::isPluginAllowed("vlc-video"));
    QVERIFY(!LinuxObsBackend::isPluginAllowed("win-capture"));
    QVERIFY(!LinuxObsBackend::isPluginAllowed("enc-amf"));
}

void TestCapture::testLinuxEncoderSelection()
{
    CaptureConfig cfg;
    cfg.encoderPreference = EncoderPreference::AutoGpu;
    cfg.lowVramOptimization = true;

    EncoderCapabilities rx6600Caps;
    rx6600Caps.vaapiH264 = true;
    rx6600Caps.vaapiHevc = true;
    rx6600Caps.vaapiAv1 = false;

    cfg.codec = VideoCodec::H264;
    const auto h264Spec = LinuxObsBackend::selectEncoder(cfg, rx6600Caps);
    QCOMPARE(QString::fromStdString(h264Spec.familyLabel), QStringLiteral("VAAPI"));
    QCOMPARE(QString::fromStdString(h264Spec.obsEncoderId), QStringLiteral("ffmpeg_vaapi_tex"));
    QCOMPARE(h264Spec.isHardware, true);
    QCOMPARE(h264Spec.bFrames, 0);
    QCOMPARE(h264Spec.lookahead, false);

    cfg.codec = VideoCodec::Hevc;
    const auto hevcSpec = LinuxObsBackend::selectEncoder(cfg, rx6600Caps);
    QCOMPARE(QString::fromStdString(hevcSpec.familyLabel), QStringLiteral("VAAPI"));
    QCOMPARE(QString::fromStdString(hevcSpec.obsEncoderId), QStringLiteral("hevc_ffmpeg_vaapi_tex"));

    cfg.codec = VideoCodec::Av1;
    const auto av1FallbackSpec = LinuxObsBackend::selectEncoder(cfg, rx6600Caps);
    QCOMPARE(QString::fromStdString(av1FallbackSpec.obsEncoderId), QStringLiteral("hevc_ffmpeg_vaapi_tex"));

    EncoderCapabilities vaapiAv1Caps = rx6600Caps;
    vaapiAv1Caps.vaapiAv1 = true;
    const auto vaapiAv1Spec = LinuxObsBackend::selectEncoder(cfg, vaapiAv1Caps);
    QCOMPARE(QString::fromStdString(vaapiAv1Spec.familyLabel), QStringLiteral("VAAPI"));
    QCOMPARE(QString::fromStdString(vaapiAv1Spec.obsEncoderId), QStringLiteral("av1_ffmpeg_vaapi_tex"));

    EncoderCapabilities nvCaps;
    nvCaps.nvencH264 = true;
    nvCaps.nvencHevc = true;
    nvCaps.nvencAv1 = true;
    cfg.codec = VideoCodec::Av1;
    const auto nvSpec = LinuxObsBackend::selectEncoder(cfg, nvCaps);
    QCOMPARE(QString::fromStdString(nvSpec.familyLabel), QStringLiteral("NVENC"));
    QCOMPARE(QString::fromStdString(nvSpec.obsEncoderId), QStringLiteral("obs_nvenc_av1_tex"));
    QCOMPARE(nvSpec.bFrames, 0);
    QCOMPARE(nvSpec.adaptiveQuantization, false);

    // Two cards: the one that draws the screen also records it.
    EncoderCapabilities bothCaps = nvCaps;
    bothCaps.vaapiH264 = true;
    cfg.codec = VideoCodec::H264;
    QCOMPARE(QString::fromStdString(LinuxObsBackend::selectEncoder(cfg, bothCaps).familyLabel), QStringLiteral("VAAPI"));
    bothCaps.nvidiaDisplay = true;
    QCOMPARE(QString::fromStdString(LinuxObsBackend::selectEncoder(cfg, bothCaps).familyLabel), QStringLiteral("NVENC"));

    cfg.encoderPreference = EncoderPreference::CpuX264;
    const auto x264Spec = LinuxObsBackend::selectEncoder(cfg, rx6600Caps);
    QCOMPARE(QString::fromStdString(x264Spec.familyLabel), QStringLiteral("x264"));
    QCOMPARE(QString::fromStdString(x264Spec.obsEncoderId), QStringLiteral("obs_x264"));
    QCOMPARE(x264Spec.isHardware, false);
    QCOMPARE(x264Spec.bFrames, 0);
    QCOMPARE(x264Spec.x264Lookahead, 0);
}

void TestCapture::testLinuxNonGameProcesses()
{
    QVERIFY(obs_common::isNonGameProcess("plasmashell"));
    QVERIFY(obs_common::isNonGameProcess("/usr/bin/kwin_wayland"));
    QVERIFY(obs_common::isNonGameProcess("dolphin"));
    QVERIFY(obs_common::isNonGameProcess("org.kde.dolphin"));
    QVERIFY(obs_common::isNonGameProcess("konsole"));
    QVERIFY(obs_common::isNonGameProcess("alacritty"));
    QVERIFY(obs_common::isNonGameProcess("firefox"));
    QVERIFY(obs_common::isNonGameProcess("vesktop"));
    QVERIFY(obs_common::isNonGameProcess("code"));
    QVERIFY(obs_common::isNonGameProcess("fragman"));
    QVERIFY(obs_common::isNonGameProcess("/opt/Fragman/Fragman"));

    QVERIFY(obs_common::isNonGameProcess("flameshot"));
    QVERIFY(obs_common::isNonGameProcess("/usr/lib/electron39/electron"));
    QVERIFY(obs_common::isNonGameProcess("electron39"));
    QVERIFY(!obs_common::isNonGameProcess("electronauts"));
    QCOMPARE(obs_common::windowsProgramName("Z:\\games\\Elden Ring\\eldenring.exe"), std::string("eldenring.exe"));
    QCOMPARE(obs_common::windowsProgramName("/usr/bin/wineserver"), std::string());
    QVERIFY(!obs_common::isNonGameProcess("hl2_linux"));
    QVERIFY(!obs_common::isNonGameProcess("/games/cs2"));
    QVERIFY(!obs_common::isNonGameProcess("eldenring.exe"));
    QVERIFY(!obs_common::isNonGameProcess("VALORANT-Win64-Shipping.exe"));
}

void TestCapture::testWatchdogPortalPendingGrace()
{
    MockCaptureBackend backend;
    CaptureConfig cfg;
    QVERIFY(backend.initialize(cfg));
    QVERIFY(backend.armReplay(60, 1024));

    backend.healthState = CaptureHealth::PortalPending;
    backend.frameCounter = 0;

    Watchdog watchdog(&backend, 40);
    watchdog.start();

    for (int i = 0; i < 5; ++i) {
        watchdog.notifyDisplayOrPowerChange();
        watchdog.checkNow();
        QTest::qWait(25);
    }
    QCOMPARE(backend.recoverCalls, 0);
    QCOMPARE(watchdog.recoveryCount(), 0);
    QVERIFY(watchdog.isHealthy());

    backend.healthState = CaptureHealth::Healthy;
    backend.frameCounter = 12;
    watchdog.checkNow();
    QTest::qWait(25);
    watchdog.checkNow();
    QTest::qWait(25);
    watchdog.checkNow();
    QVERIFY(backend.recoverCalls >= 1);
    watchdog.stop();
}
#endif

QTEST_MAIN(TestCapture)
#include "test_capture.moc"
