#ifdef _WIN32
#include "capture/WindowsObsBackend.h"
#elif defined(__linux__)
#include "capture/LinuxObsBackend.h"
#endif
#include "core/AppCore.h"
#include "core/ConfigManager.h"
#include "core/FormerName.h"
#include "core/Updater.h"
#ifdef __linux__
#include "core/LinuxDesktopIntegration.h"
#endif

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QPixmapCache>
#include <QQuickStyle>
#include <QQuickWindow>

#ifdef Q_OS_UNIX
#include <QSocketNotifier>

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#endif

#include <clocale>
#include <memory>

#ifdef Q_OS_UNIX
namespace {

int g_signalPipeReadFd = -1;
volatile sig_atomic_t g_signalPipeWriteFd = -1;

void posixShutdownSignalHandler(int)
{
    const int savedErrno = errno;
    const int fd = static_cast<int>(g_signalPipeWriteFd);
    if (fd >= 0) {
        const char byte = 1;
        const ssize_t written = ::write(fd, &byte, 1);
        (void)written;
    }
    errno = savedErrno;
}

class PosixShutdownSignalGuard {
public:
    explicit PosixShutdownSignalGuard(QCoreApplication* app)
        : m_app(app)
    {
        if (!m_app) {
            return;
        }
        int fds[2] = {-1, -1};
        if (::pipe(fds) != 0) {
            return;
        }
        for (int fd : fds) {
            const int fl = ::fcntl(fd, F_GETFL, 0);
            if (fl >= 0) {
                (void)::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
            }
            const int fdFlags = ::fcntl(fd, F_GETFD, 0);
            if (fdFlags >= 0) {
                (void)::fcntl(fd, F_SETFD, fdFlags | FD_CLOEXEC);
            }
        }

        g_signalPipeReadFd = fds[0];
        g_signalPipeWriteFd = static_cast<sig_atomic_t>(fds[1]);

        m_notifier = new QSocketNotifier(g_signalPipeReadFd, QSocketNotifier::Read, m_app);
        QObject::connect(m_notifier, &QSocketNotifier::activated, m_app, [this]() {
            if (m_notifier) {
                m_notifier->setEnabled(false);
            }
            char buf[64];
            while (g_signalPipeReadFd >= 0 && ::read(g_signalPipeReadFd, buf, sizeof(buf)) > 0) {
            }
            QCoreApplication::quit();
        });

        struct sigaction sa{};
        sa.sa_handler = posixShutdownSignalHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        m_installedInt = (::sigaction(SIGINT, &sa, &m_prevInt) == 0);
        m_installedTerm = (::sigaction(SIGTERM, &sa, &m_prevTerm) == 0);
        m_installedHup = (::sigaction(SIGHUP, &sa, &m_prevHup) == 0);
        if (!m_installedInt && !m_installedTerm && !m_installedHup) {
            cleanup();
        }
    }

    ~PosixShutdownSignalGuard()
    {
        cleanup();
    }

    PosixShutdownSignalGuard(const PosixShutdownSignalGuard&) = delete;
    PosixShutdownSignalGuard& operator=(const PosixShutdownSignalGuard&) = delete;

private:
    void cleanup()
    {
        if (m_installedInt) {
            ::sigaction(SIGINT, &m_prevInt, nullptr);
            m_installedInt = false;
        }
        if (m_installedTerm) {
            ::sigaction(SIGTERM, &m_prevTerm, nullptr);
            m_installedTerm = false;
        }
        if (m_installedHup) {
            ::sigaction(SIGHUP, &m_prevHup, nullptr);
            m_installedHup = false;
        }

        delete m_notifier;
        m_notifier = nullptr;

        const int writeFd = static_cast<int>(g_signalPipeWriteFd);
        g_signalPipeWriteFd = -1;
        if (writeFd >= 0) {
            ::close(writeFd);
        }
        if (g_signalPipeReadFd >= 0) {
            ::close(g_signalPipeReadFd);
            g_signalPipeReadFd = -1;
        }
    }

    QCoreApplication* m_app = nullptr;
    QSocketNotifier* m_notifier = nullptr;
    struct sigaction m_prevInt{};
    struct sigaction m_prevTerm{};
    struct sigaction m_prevHup{};
    bool m_installedInt = false;
    bool m_installedTerm = false;
    bool m_installedHup = false;
};

}
#endif

#ifdef __linux__
namespace {

void prepareDesktopIdentity(int argc, char* argv[])
{
    const QByteArray platform = qgetenv("QT_QPA_PLATFORM");
    bool interactive = !platform.startsWith("offscreen") && !platform.startsWith("minimal");
    for (int i = 1; i < argc; ++i) {
        const QByteArrayView arg(argv[i]);
        if (arg == "--version" || arg == "-v" || arg == "--help" || arg == "-h" || arg == "--help-all" ||
            arg == "offscreen") {
            interactive = false;
        }
    }
    if (interactive) {
        fragman::former_name::removeDesktopEntry();
        fragman::ensureDesktopEntry();
    }
    QGuiApplication::setDesktopFileName(fragman::desktopAppId());
}

}
#endif

int main(int argc, char* argv[])
{
#ifdef __linux__
    std::signal(SIGPIPE, SIG_IGN);
    // Qt clears the variable when it starts.
    const QByteArray activationToken = qgetenv("XDG_ACTIVATION_TOKEN");
    prepareDesktopIdentity(argc, argv);
#endif
#ifdef _WIN32
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
#endif

    QQuickStyle::setStyle(QStringLiteral("Basic"));

    int rc = 0;
    bool restart = false;
    {
        QApplication app(argc, argv);
        QPixmapCache::setCacheLimit(2048);
        std::setlocale(LC_NUMERIC, "C");
        app.setApplicationName(QStringLiteral("Fragman"));
        app.setApplicationVersion(QStringLiteral(FRAGMAN_VERSION));
        app.setQuitOnLastWindowClosed(false);

        QCommandLineParser parser;
        parser.setApplicationDescription(QStringLiteral("Fragman — Offline Capture & Media Studio"));
        parser.addHelpOption();
        parser.addVersionOption();
        const QCommandLineOption minimizedOption(
            QStringList{QStringLiteral("m"), QStringLiteral("minimized")},
            QStringLiteral("Start directly in system tray with 0 MB UI memory."));
        parser.addOption(minimizedOption);
        const QCommandLineOption showOption(
            QStringList{QStringLiteral("s"), QStringLiteral("show")},
            QStringLiteral("Force showing the main window on startup."));
        parser.addOption(showOption);
        const QCommandLineOption doOption(
            QStringLiteral("do"),
            QStringLiteral("Tell the running app to do something: saveReplay, saveLongReplay, toggleReplay, "
                           "toggleRecording, captureFullscreen, captureRegion, editScreenshot or addBookmark."),
            QStringLiteral("action"));
        parser.addOption(doOption);
        QCommandLineOption updatedOption(QStringLiteral("updated"));
        updatedOption.setFlags(QCommandLineOption::HiddenFromHelp);
        parser.addOption(updatedOption);
        parser.process(app);
        if (parser.isSet(doOption)) {
            return fragman::AppCore::requestAction(parser.value(doOption)) ? 0 : 1;
        }
        fragman::former_name::applyApplicationName();

#ifdef Q_OS_UNIX
        PosixShutdownSignalGuard signalGuard(&app);
#endif

        {
            fragman::AppCore::Options coreOptions;
#ifdef __linux__
            coreOptions.activationToken = activationToken;
#endif
            auto corePtr = std::make_unique<fragman::AppCore>(coreOptions);
            fragman::AppCore& core = *corePtr;
            if (!core.acquireSingleInstanceLock()) {
                return 0;
            }

            if (!parser.isSet(updatedOption) && fragman::hasPendingUpdate()) {
                corePtr.reset();
                QStringList arguments{QStringLiteral("--updated")};
                if (parser.isSet(minimizedOption)) {
                    arguments += QStringLiteral("--minimized");
                }
                if (parser.isSet(showOption)) {
                    arguments += QStringLiteral("--show");
                }
                fragman::applyPendingUpdate(arguments);
                return 0;
            }

#ifdef __linux__
            fragman::keepAppImageMounted();
#endif
            core.initialize();

            const bool startMinimized = !parser.isSet(showOption) &&
                (parser.isSet(minimizedOption) ||
                 (core.configManager() && core.configManager()->startMinimizedToTray()));
            if (!startMinimized) {
                core.openWindow();
            }

            rc = app.exec();
            restart = core.restartRequested();
        }

#ifdef _WIN32
        fragman::WindowsObsBackend::shutdownProcessGlobal();
#elif defined(__linux__)
        fragman::LinuxObsBackend::shutdownProcessGlobal();
#endif
        if (restart) {
            fragman::launchApplication({QStringLiteral("--show")});
        }
    }

    return rc;
}
