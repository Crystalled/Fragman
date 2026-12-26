#include "core/AppCore.h"
#include "core/ConfigManager.h"
#include "core/HotkeyManager.h"
#include "core/Updater.h"
#include "core/WindowKeys.h"
#include "core/Watchdog.h"
#include "core/Win32WindowChrome.h"
#include "editor/ExportQueue.h"
#include "editor/MediaEditorController.h"
#include "library/Database.h"
#include "library/ClipMedia.h"
#include "library/MediaText.h"
#include "library/LibraryModel.h"

#include <QAction>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QJSEngine>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPixmapCache>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QScreen>
#include <QSystemTrayIcon>
#include <QWidgetAction>
#include <QTimer>
#include <QTranslator>
#include <QWindow>

#include <spdlog/spdlog.h>
#include <algorithm>
#include <array>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <malloc.h>
#include <psapi.h>
#elif defined(__linux__)
#ifdef __GLIBC__
#include <malloc.h>
#endif
#endif

static void initBundledIconsResource()
{
#ifdef FRAGMAN_HAS_ICON_RESOURCES
    Q_INIT_RESOURCE(fragman_icons);
#endif
}

namespace fragman {

namespace {

// Raised together with the list in NewsPanel.qml.
constexpr int kNewsEdition = 1;

}

bool AppCore::introPending() const
{
    return m_config && !m_config->value(QStringLiteral("general"), QStringLiteral("introSeen"), true).toBool();
}

bool AppCore::newsPending() const
{
    return m_config && !introPending() && m_config->showNews() &&
        m_config->value(QStringLiteral("general"), QStringLiteral("newsSeen"), 0).toInt() < kNewsEdition;
}

void AppCore::finishIntro()
{
    m_config->setValue(QStringLiteral("general"), QStringLiteral("newsSeen"), kNewsEdition);
    m_config->setValue(QStringLiteral("general"), QStringLiteral("introSeen"), true);
    emit introChanged();
}

void AppCore::finishNews()
{
    m_config->setValue(QStringLiteral("general"), QStringLiteral("newsSeen"), kNewsEdition);
    emit introChanged();
}

void AppCore::setShowNews(bool enabled)
{
    m_config->setValue(QStringLiteral("general"), QStringLiteral("showNews"), enabled);
    // Only what later versions bring opens by itself, not what was skipped until now.
    finishNews();
}

void AppCore::setupApplicationTypography() const
{
    auto* guiApp = qobject_cast<QGuiApplication*>(QCoreApplication::instance());
    if (!guiApp) {
        return;
    }

    QFont appFont = guiApp->font();
    const QString configuredFamily = m_config
        ? m_config->fontFamily()
        : QStringLiteral("Barlow");
    appFont.setFamilies({configuredFamily, QStringLiteral("Segoe UI"), QStringLiteral("Noto Sans"), QStringLiteral("Sans Serif")});
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    appFont.setFeature(QFont::Tag("calt"), 1);
    appFont.setFeature(QFont::Tag("kern"), 1);
    appFont.setFeature(QFont::Tag("liga"), 1);
#endif
    guiApp->setFont(appFont);
}

QFont AppCore::titleFont(int pixelSize, bool medium) const
{
    QFont font;
    font.setFamilies({
        QStringLiteral("Barlow Condensed"),
        QStringLiteral("Segoe UI"),
        QStringLiteral("Noto Sans"),
        QStringLiteral("Sans Serif"),
    });
    font.setPixelSize(std::max(8, pixelSize));
    font.setWeight(medium ? QFont::Medium : QFont::DemiBold);
    return font;
}

QFont AppCore::monoFont(int pixelSize, bool uppercase, qreal letterSpacing, bool bold) const
{
    QFont font;
    font.setFamilies({
        QStringLiteral("Consolas"),
        QStringLiteral("JetBrains Mono"),
        QStringLiteral("Cascadia Mono"),
        QStringLiteral("DejaVu Sans Mono"),
        QStringLiteral("monospace"),
    });
    font.setPixelSize(pixelSize > 0 ? pixelSize : 13);
    font.setStyleHint(QFont::Monospace);
    if (bold) {
        font.setWeight(QFont::Bold);
    }
    if (uppercase) {
        font.setCapitalization(QFont::AllUppercase);
    }
    if (letterSpacing > 0.0) {
        font.setLetterSpacing(QFont::AbsoluteSpacing, letterSpacing);
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    font.setFeature(QFont::Tag("tnum"), 1);
#endif
    return font;
}

QIcon AppCore::createAppIcon()
{
    initBundledIconsResource();

    QIcon icon;
    constexpr std::array<int, 7> iconSizes{16, 24, 32, 48, 64, 128, 256};
    for (const int sz : iconSizes) {
        const QPixmap pm(QStringLiteral(":/icons/fragman_%1.png").arg(sz));
        if (!pm.isNull()) {
            icon.addPixmap(pm);
        }
    }
    if (!icon.isNull()) {
        return icon;
    }

    constexpr std::array<int, 5> fallbackSizes{16, 24, 32, 48, 64};

    for (const int sz : fallbackSizes) {
        QPixmap pm(sz, sz);
        pm.fill(Qt::transparent);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);

        const qreal radius = sz * 0.22;
        const QRectF outer(0.5, 0.5, sz - 1.0, sz - 1.0);
        p.setPen(QPen(QColor(QStringLiteral("#242728")), 1.0));
        p.setBrush(QColor(QStringLiteral("#0d0d0d")));
        p.drawRoundedRect(outer, radius, radius);

        const qreal ringInset = sz * 0.27;
        const QRectF ringRect(ringInset, ringInset, sz - (ringInset * 2.0), sz - (ringInset * 2.0));
        p.setPen(QPen(QColor(QStringLiteral("#ffffff")), std::max(1.5, sz * 0.08)));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(ringRect);

        const qreal dotRadius = std::max(2.0, sz * 0.11);
        const QPointF dotCenter(sz * 0.72, sz * 0.28);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(QStringLiteral("#59d499")));
        p.drawEllipse(dotCenter, dotRadius, dotRadius);

        icon.addPixmap(pm);
    }

    return icon;
}

void AppCore::setupTrayIcon()
{
    if (!m_options.enableTray || !QSystemTrayIcon::isSystemTrayAvailable()) {
        if (m_logger && m_trayAttempts == 0) {
            m_logger->info("System tray unavailable or disabled in current environment.");
        }
        // Started with the session, the app can be ready before the panel is.
        if (m_options.enableTray && m_trayAttempts++ < 40) {
            QTimer::singleShot(3000, this, &AppCore::setupTrayIcon);
        }
        return;
    }

    m_trayMenu = std::make_unique<QMenu>();
#ifdef _WIN32
    // Linux desktops draw the menu themselves.
    m_trayMenu->setObjectName(QStringLiteral("trayMenu"));
    m_trayMenu->setWindowFlags(m_trayMenu->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    m_trayMenu->setAttribute(Qt::WA_TranslucentBackground);
    m_trayMenu->setStyleSheet(QStringLiteral(
        "QMenu { background: #121214; border: 1px solid #3D3D42; border-radius: 6px; padding: 6px;"
        " font-family: 'Barlow', 'Segoe UI'; font-size: 14px; font-weight: 500; }"
        "QMenu::item { color: #FFFFFF; min-width: 210px; padding: 8px 12px; border-radius: 3px; }"
        "QMenu::item:selected { background: #2C2C30; }"
        "QMenu::item:disabled { color: #6C6C72; background: transparent; }"
        "QMenu::separator { height: 1px; background: #232326; margin: 5px 6px; }"));
    m_trayStatus = new QLabel;
    m_trayStatus->setObjectName(QStringLiteral("trayStatus"));
    m_trayStatus->setContentsMargins(12, 6, 12, 8);
    auto* header = new QWidgetAction(m_trayMenu.get());
    header->setDefaultWidget(m_trayStatus);
    m_trayMenu->addAction(header);
#endif
    m_openAction = m_trayMenu->addAction(QString());
    m_trayMenu->addSeparator();
    m_saveReplayAction = m_trayMenu->addAction(QString());
    m_saveLongReplayAction = m_trayMenu->addAction(QString());
    m_toggleRecordAction = m_trayMenu->addAction(QString());
    m_toggleReplayAction = m_trayMenu->addAction(QString());
    m_trayMenu->addSeparator();
    m_captureFullscreenAction = m_trayMenu->addAction(QString());
    m_captureRegionAction = m_trayMenu->addAction(QString());
    m_editScreenshotAction = m_trayMenu->addAction(QString());
    m_trayMenu->addSeparator();
    m_openFolderAction = m_trayMenu->addAction(QString());
    m_openSettingsAction = m_trayMenu->addAction(QString());
    m_trayMenu->addSeparator();
    m_updateAction = m_trayMenu->addAction(QString());
    m_quitAction = m_trayMenu->addAction(QString());

    connect(m_openAction, &QAction::triggered, this, &AppCore::openWindow);
    // The menu fades out for a moment and would be in the picture.
    connect(m_captureFullscreenAction, &QAction::triggered, this, [this]() {
        QTimer::singleShot(300, this, &AppCore::captureFullscreenScreenshot);
    });
    connect(m_captureRegionAction, &QAction::triggered, this, [this]() {
        QTimer::singleShot(300, this, &AppCore::captureRegionScreenshot);
    });
    connect(m_editScreenshotAction, &QAction::triggered, this, [this]() {
        QTimer::singleShot(300, this, &AppCore::editScreenshot);
    });
    connect(m_toggleReplayAction, &QAction::triggered, this, &AppCore::toggleReplayArm);
    connect(m_saveReplayAction, &QAction::triggered, this, &AppCore::saveReplayClip);
    connect(m_saveLongReplayAction, &QAction::triggered, this, &AppCore::saveLongReplayClip);
    connect(m_toggleRecordAction, &QAction::triggered, this, &AppCore::toggleRecording);
    connect(m_openFolderAction, &QAction::triggered, this, &AppCore::openOutputDirectory);
    connect(m_openSettingsAction, &QAction::triggered, this, [this]() {
        openWindow();
        if (m_mainWindow) {
            QMetaObject::invokeMethod(m_mainWindow.data(), "switchToTab", Q_ARG(QVariant, 2));
        }
    });
    connect(m_updateAction, &QAction::triggered, this, &AppCore::restartToUpdate);
    connect(m_quitAction, &QAction::triggered, this, &AppCore::quitApplication);
    connect(m_trayMenu.get(), &QMenu::aboutToShow, this, &AppCore::updateTrayMenuTexts);

    m_trayIcon = std::make_unique<QSystemTrayIcon>(m_appIcon);
    m_trayIcon->setContextMenu(m_trayMenu.get());
    m_trayIcon->setToolTip(QStringLiteral("Fragman"));

    connect(m_trayIcon.get(), &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            openWindow();
        }
    });

    m_trayIcon->show();
    updateTrayMenuTexts();
    emit trayChanged();
}

bool AppCore::trayActive() const
{
    return m_trayIcon != nullptr;
}

void AppCore::updateTrayMenuTexts()
{
    if (!m_trayIcon) {
        return;
    }

    const bool avail = backendAvailable();
    const bool armed = replayArmed();
    const bool rec = recordingActive();
    const int durationSec = m_config ? m_config->currentReplaySec() : 60;
    const auto withShortcut = [this](const QString& text, HotkeyManager::HotkeyAction action) {
#ifdef _WIN32
        const QString sequence = m_hotkeyManager ? m_hotkeyManager->bindingSequence(action) : QString();
        return sequence.isEmpty() ? text : text + QLatin1Char('\t') + sequence;
#else
        Q_UNUSED(action);
        return text;
#endif
    };

    if (m_trayStatus) {
        const bool healthy = !m_watchdog || m_watchdog->isHealthy();
        const QString color = !healthy || rec ? QStringLiteral("#FF4B4B")
            : (armed ? QStringLiteral("#FFD84A") : QStringLiteral("#8C8C92"));
        const QString text = !healthy ? statusText()
            : (rec ? tr("Kayıt sürüyor") : (armed ? tr("Son %1 saniye hazır").arg(durationSec) : tr("Anlık tekrar kapalı")));
        m_trayStatus->setText(QStringLiteral("<div style='font-family:\"Barlow Condensed\";font-size:22px;font-weight:600;"
                                             "color:#FFFFFF'>Fragman</div><div style='margin-top:4px;font-size:13px;color:%1'>%2</div>")
                                  .arg(color, text.toHtmlEscaped()));
    }
    m_openAction->setText(tr("Fragman’ı aç"));
    m_saveReplayAction->setText(withShortcut(tr("Son %1 saniyeyi kaydet").arg(durationSec), HotkeyManager::HotkeyAction::SaveReplay));
    m_saveReplayAction->setEnabled(avail && armed);
    m_saveLongReplayAction->setText(
        withShortcut(tr("Son %1 saniyeyi kaydet").arg(durationSec * 2), HotkeyManager::HotkeyAction::SaveLongReplay));
    m_saveLongReplayAction->setEnabled(avail && armed);
    m_saveLongReplayAction->setVisible(m_longReplayShortcut);
    m_toggleRecordAction->setText(withShortcut(rec ? tr("Kaydı durdur") : tr("Kaydı başlat"),
                                               HotkeyManager::HotkeyAction::ToggleRecording));
    m_toggleRecordAction->setEnabled(avail);
    m_toggleReplayAction->setText(withShortcut(armed ? tr("Anlık tekrarı kapat") : tr("Anlık tekrarı aç"),
                                               HotkeyManager::HotkeyAction::ToggleReplay));
    m_toggleReplayAction->setEnabled(avail);
    m_captureFullscreenAction->setText(withShortcut(tr("Ekran görüntüsü al"), HotkeyManager::HotkeyAction::CaptureFullscreen));
    m_captureRegionAction->setText(withShortcut(tr("Alan seçip yakala"), HotkeyManager::HotkeyAction::CaptureRegion));
    m_editScreenshotAction->setText(withShortcut(tr("Düzenleyerek yakala"), HotkeyManager::HotkeyAction::EditScreenshot));
    m_openFolderAction->setText(tr("Klip klasörünü aç"));
    m_openSettingsAction->setText(tr("Ayarlar"));
    m_updateAction->setText(tr("Güncelle ve yeniden başlat"));
    m_updateAction->setVisible(m_updater && m_updater->state() == QStringLiteral("ready"));
    m_quitAction->setText(tr("Çıkış"));
    m_trayIcon->setToolTip(QStringLiteral("Fragman — %1").arg(statusText()));
}

QQmlApplicationEngine* AppCore::qmlEngine() const { return m_engine.get(); }
QQuickWindow* AppCore::mainWindow() const { return m_mainWindow.data(); }
bool AppCore::isWindowOpen() const { return m_engine != nullptr && !m_mainWindow.isNull(); }

QString AppCore::statusKind() const
{
    if (m_watchdog && !m_watchdog->isHealthy()) {
        return QStringLiteral("recovering");
    }
    if (recordingActive()) {
        return QStringLiteral("recording");
    }
    if (replayArmed()) {
        return QStringLiteral("armed");
    }
    return QStringLiteral("ready");
}

QString AppCore::statusText() const
{
    if (m_watchdog && !m_watchdog->isHealthy()) {
        return tr("Yeniden Bağlanıyor");
    }
    if (recordingActive()) {
        return tr("Kayıtta");
    }
    if (replayArmed()) {
        return tr("Anlık Tekrar");
    }
    return tr("Hazır");
}

QString AppCore::currentLanguage() const { return m_currentLanguage; }

bool AppCore::eventFilter(QObject* watched, QEvent* event)
{
#ifdef __linux__
    if (watched == m_mainWindow && hotkeyCaptureActive() && event->type() == QEvent::FocusOut) {
        cancelHotkeyCapture();
    }
#endif
    if (watched == m_mainWindow && !hotkeyCaptureActive()) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto* me = static_cast<const QMouseEvent*>(event);
            if (me->button() == Qt::BackButton) {
                emit navigateBackRequested();
                return true;
            }
            if (me->button() == Qt::ForwardButton) {
                emit navigateForwardRequested();
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            const auto* me = static_cast<const QMouseEvent*>(event);
            if (me->button() == Qt::BackButton || me->button() == Qt::ForwardButton) {
                return true;
            }
        } else if (event->type() == QEvent::KeyRelease) {
            const auto* ke = static_cast<const QKeyEvent*>(event);
            if (!ke->isAutoRepeat() && m_windowKeys && m_windowKeys->isPlayKey(ke->key())) {
                emit playKeyReleased();
            }
        } else if (event->type() == QEvent::FocusOut) {
            emit playKeyReleased();
        } else if (event->type() == QEvent::KeyPress) {
            const auto* ke = static_cast<const QKeyEvent*>(event);
            if (ke->key() == Qt::Key_Back) {
                emit navigateBackRequested();
                return true;
            }
            if (ke->key() == Qt::Key_Forward) {
                emit navigateForwardRequested();
                return true;
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

void AppCore::rememberWindowPlacement()
{
    if (!m_config || !m_mainWindow || m_mainWindow->width() <= 0 || m_mainWindow->height() <= 0 ||
        (m_mainWindow->windowStates() & (Qt::WindowMinimized | Qt::WindowFullScreen))) {
        return;
    }
    const bool maximized = m_mainWindow->windowStates() & Qt::WindowMaximized;
    if (!maximized) {
        m_config->setWindowSize(m_mainWindow->width(), m_mainWindow->height());
    }
    m_config->setWindowPlacement(m_mainWindow->position(), maximized);
}

QVariantMap AppCore::startPlacement() const
{
    const QScreen* primary = QGuiApplication::primaryScreen();
    if (!m_config || !primary) {
        return {};
    }
    const QSize size(m_config->windowWidth(), m_config->windowHeight());
    if (const auto saved = m_config->windowPosition()) {
        // The title bar has to be within reach, a monitor can be gone since the last time.
        const QRect titleBar(*saved, QSize(size.width(), 40));
        for (const QScreen* screen : QGuiApplication::screens()) {
            const QRect visible = screen->availableGeometry().intersected(titleBar);
            if (visible.width() >= 160 && visible.height() >= 30) {
                return {{QStringLiteral("x"), saved->x()}, {QStringLiteral("y"), saved->y()}};
            }
        }
    }
    const QRect area = primary->availableGeometry();
    return {{QStringLiteral("x"), area.x() + std::max(0, (area.width() - size.width()) / 2)},
            {QStringLiteral("y"), area.y() + std::max(0, (area.height() - size.height()) / 2)}};
}

void AppCore::openWindow()
{
    if (!m_initialized) {
        initialize();
    }

    if (m_delayedTrayTrimTimer) {
        m_delayedTrayTrimTimer->stop();
    }
    if (m_trayMaintenanceTimer) {
        m_trayMaintenanceTimer->stop();
    }

    if (m_teardownPending) {
        m_reopenAfterTeardown = true;
        return;
    }

    if (m_engine && m_mainWindow) {
        if (m_mainWindow->windowStates() & Qt::WindowMinimized) {
            m_mainWindow->setWindowStates(m_mainWindow->windowStates() & ~Qt::WindowMinimized);
        }
        m_mainWindow->show();
        m_mainWindow->raise();
        m_mainWindow->requestActivate();
        refreshSystemMetrics();
        if (m_metricsTimer && !m_metricsTimer->isActive()) {
            m_metricsTimer->start();
        }
        if (m_uiGcTimer && !m_uiGcTimer->isActive()) {
            m_uiGcTimer->start();
        }
        return;
    }

    refreshSystemMetrics();
    refreshMonitors();

    auto engine = std::make_unique<QQmlApplicationEngine>();
    QJSEngine::setObjectOwnership(this, QJSEngine::CppOwnership);
    if (m_config) {
        QJSEngine::setObjectOwnership(m_config.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("configManager"), m_config.get());
    }
    if (m_libraryModel) {
        QJSEngine::setObjectOwnership(m_libraryModel.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("libraryModel"), m_libraryModel.get());
    }
    if (m_editorController) {
        QJSEngine::setObjectOwnership(m_editorController.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("editorController"), m_editorController.get());
    }
    if (m_exportQueue) {
        QJSEngine::setObjectOwnership(m_exportQueue.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("exportQueue"), m_exportQueue.get());
    }
    if (m_windowKeys) {
        QJSEngine::setObjectOwnership(m_windowKeys.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("windowKeys"), m_windowKeys.get());
    }
    if (m_updater) {
        QJSEngine::setObjectOwnership(m_updater.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("updater"), m_updater.get());
    }
    if (m_clipModel && m_shotModel && m_clipMedia) {
        QJSEngine::setObjectOwnership(m_clipModel.get(), QJSEngine::CppOwnership);
        QJSEngine::setObjectOwnership(m_shotModel.get(), QJSEngine::CppOwnership);
        QJSEngine::setObjectOwnership(m_clipMedia.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("clipModel"), m_clipModel.get());
        engine->rootContext()->setContextProperty(QStringLiteral("shotModel"), m_shotModel.get());
        engine->rootContext()->setContextProperty(QStringLiteral("clipMedia"), m_clipMedia.get());
    }
    engine->rootContext()->setContextProperty(QStringLiteral("appCore"), this);
    engine->addImageProvider(QStringLiteral("backdrop"), new BackdropProvider);

    engine->setInitialProperties(startPlacement());
    engine->loadFromModule(QStringLiteral("Fragman.UI"), QStringLiteral("Main"));

    QQuickWindow* rootWindow = nullptr;
    for (QObject* rootObj : engine->rootObjects()) {
        if (auto* win = qobject_cast<QQuickWindow*>(rootObj)) {
            rootWindow = win;
            break;
        }
    }

    if (!rootWindow) {
        if (m_logger) {
            m_logger->error("Failed to load Fragman.UI/Main QML module.");
        }
        engine.reset();
        return;
    }

    rootWindow->setPersistentGraphics(false);
    rootWindow->setPersistentSceneGraph(false);
    rootWindow->setIcon(m_appIcon);

    m_windowChrome = std::make_unique<Win32WindowChrome>();
    if (m_windowChrome->attach(rootWindow) && m_logger) {
        m_logger->info("Win32 frameless DWM chrome attached (rounded corners + native snap).");
    }

    m_engine = std::move(engine);
    m_mainWindow = rootWindow;
    m_wasFullscreen = false;
    rootWindow->installEventFilter(this);
    ++m_engineGeneration;

    if (m_config && m_config->windowMaximized()) {
        m_mainWindow->showMaximized();
    }
    m_mainWindow->raise();
    m_mainWindow->requestActivate();

    if (m_metricsTimer) {
        m_metricsTimer->start();
    }
    if (m_uiGcTimer) {
        m_uiGcTimer->start();
    }

    connect(rootWindow, &QWindow::visibilityChanged, this, [this](QWindow::Visibility vis) {
        if (m_shuttingDown) {
            return;
        }
        const bool nowFullscreen = (vis == QWindow::FullScreen);
        if (m_windowChrome && nowFullscreen != m_wasFullscreen) {
            m_wasFullscreen = nowFullscreen;
            m_windowChrome->syncWindowState(nowFullscreen);
        } else {
            m_wasFullscreen = nowFullscreen;
        }
        if (vis == QWindow::Minimized) {
            if (m_metricsTimer) {
                m_metricsTimer->stop();
            }
            if (m_uiGcTimer) {
                m_uiGcTimer->stop();
            }
            if (m_mainWindow) {
                m_mainWindow->releaseResources();
            }
            if (m_engine) {
                m_engine->trimComponentCache();
                m_engine->collectGarbage();
            }
            QPixmapCache::clear();
            if (m_database && m_database->isOpen()) {
                m_database->shrinkMemory(true);
            }
            trimProcessMemory(false);
        } else if (vis == QWindow::Hidden) {
            if (m_metricsTimer) {
                m_metricsTimer->stop();
            }
            if (m_uiGcTimer) {
                m_uiGcTimer->stop();
            }
        } else {
            refreshSystemMetrics();
            if (m_metricsTimer && !m_metricsTimer->isActive()) {
                m_metricsTimer->start();
            }
            if (m_uiGcTimer && !m_uiGcTimer->isActive()) {
                m_uiGcTimer->start();
            }
        }
    });

    if (m_uiTrimDebounceTimer) {
        m_uiTrimDebounceTimer->start(1500);
    }

    updateTrayMenuTexts();
    emit windowStateChanged();

    if (m_logger) {
        m_logger->info("QQmlApplicationEngine created (generation={}).", m_engineGeneration);
    }
}

void AppCore::requestUiMemoryTrim()
{
    if (m_shuttingDown || !m_engine || !m_uiTrimDebounceTimer) {
        return;
    }
    m_uiTrimDebounceTimer->start(150);
}

void AppCore::trimOpenUiMemory()
{
    if (m_shuttingDown || !m_engine) {
        return;
    }
    m_engine->trimComponentCache();
    m_engine->collectGarbage();
    QPixmapCache::clear();
    if (m_database && m_database->isOpen()) {
        m_database->shrinkMemory(false);
    }
#ifdef _WIN32
    _heapmin();
    if (HANDLE h = GetProcessHeap()) {
        HeapCompact(h, 0);
    }
    if (!(m_editorController && m_editorController->hasMedia())) {
        EmptyWorkingSet(GetCurrentProcess());
    }
#elif defined(__linux__) && defined(__GLIBC__)
    malloc_trim(0);
#endif
    refreshSystemMetrics();
}

void AppCore::trimProcessMemory(bool compactHeaps)
{
    QPixmapCache::clear();
    if (m_database && m_database->isOpen()) {
        m_database->shrinkMemory(true);
    }
#ifdef _WIN32
    if (compactHeaps) {
        _heapmin();
        if (HANDLE h = GetProcessHeap()) {
            HeapCompact(h, 0);
        }
    }
    EmptyWorkingSet(GetCurrentProcess());
#elif defined(__linux__) && defined(__GLIBC__)
    if (compactHeaps) {
        malloc_trim(0);
    }
#else
    Q_UNUSED(compactHeaps);
#endif
}

void AppCore::requestUiTeardown()
{
    if (!m_engine || m_teardownPending) {
        return;
    }

    m_teardownPending = true;
    QTimer::singleShot(0, this, &AppCore::destroyUiEngine);
}

void AppCore::destroyUiEngine()
{
    m_teardownPending = false;
    cancelHotkeyCapture();
    if (m_metricsTimer) {
        m_metricsTimer->stop();
    }
    if (m_uiGcTimer) {
        m_uiGcTimer->stop();
    }
    if (m_uiTrimDebounceTimer) {
        m_uiTrimDebounceTimer->stop();
    }
    if (m_editorController) {
        m_editorController->closeMedia();
    }
    if (!m_engine) {
        if (m_reopenAfterTeardown) {
            m_reopenAfterTeardown = false;
            openWindow();
        }
        return;
    }

    if (m_windowChrome) {
        m_windowChrome->detach();
        m_windowChrome.reset();
    }

    std::unique_ptr<QQmlApplicationEngine> engine = std::move(m_engine);
    if (m_mainWindow) {
        if (m_mainWindow->isVisible()) {
            rememberWindowPlacement();
        }
        m_mainWindow->removeEventFilter(this);
    }
    m_mainWindow.clear();
    m_wasFullscreen = false;

    const QList<QObject*> roots = engine->rootObjects();
    for (QObject* obj : roots) {
        if (auto* win = qobject_cast<QQuickWindow*>(obj)) {
            win->close();
            win->releaseResources();
        }
    }

    engine->clearComponentCache();
    engine->collectGarbage();
    engine.reset();

    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    trimProcessMemory(true);
    if (!m_shuttingDown && !m_reopenAfterTeardown) {
        if (m_delayedTrayTrimTimer) {
            m_delayedTrayTrimTimer->start(1500);
        }
        if (m_trayMaintenanceTimer) {
            m_trayMaintenanceTimer->start(30000);
        }
    }

    ++m_teardownCount;
    updateTrayMenuTexts();
    emit windowStateChanged();

    if (m_logger) {
        m_logger->info("QQmlApplicationEngine destroyed completely (generation={}, teardowns={}).",
                       m_engineGeneration,
                       m_teardownCount);
        m_logger->flush();
    }

    if (m_reopenAfterTeardown) {
        m_reopenAfterTeardown = false;
        openWindow();
    }
}

void AppCore::applyTranslator(const QString& locale)
{
    if (m_translator) {
        QCoreApplication::removeTranslator(m_translator.get());
        m_translator.reset();
    }
    if (m_qtTranslator) {
        QCoreApplication::removeTranslator(m_qtTranslator.get());
        m_qtTranslator.reset();
    }

    if (locale == QStringLiteral("tr_TR")) {
        auto qtTranslator = std::make_unique<QTranslator>();
        const QString qtDir = QCoreApplication::applicationDirPath() + QStringLiteral("/translations");
        if (qtTranslator->load(QStringLiteral("qt_tr"), qtDir)) {
            QCoreApplication::installTranslator(qtTranslator.get());
            m_qtTranslator = std::move(qtTranslator);
        }
        return;
    }

    auto translator = std::make_unique<QTranslator>();
    const QString resourcePath = QStringLiteral(":/i18n/%1.qm").arg(locale);
    if (translator->load(resourcePath)) {
        QCoreApplication::installTranslator(translator.get());
        m_translator = std::move(translator);
    } else if (m_logger) {
        m_logger->warn("Failed to load translation resource '{}'.", resourcePath.toStdString());
    }
}

void AppCore::setLanguage(const QString& locale)
{
    const QString normalized = (locale == QStringLiteral("tr_TR"))
        ? QStringLiteral("tr_TR")
        : QStringLiteral("en_US");

    if (m_currentLanguage == normalized && (normalized == QStringLiteral("tr_TR") || m_translator != nullptr)) {
        return;
    }

    m_currentLanguage = normalized;
    applyTranslator(m_currentLanguage);
    media_text::setLanguage(m_currentLanguage);
    for (LibraryModel* model : {m_libraryModel.get(), m_clipModel.get(), m_shotModel.get()}) {
        if (model) {
            model->refreshTexts();
        }
    }
    if (m_editorController) {
        m_editorController->refreshCurrent();
    }

    if (m_config) {
        m_config->setValue(QStringLiteral("general"), QStringLiteral("language"), m_currentLanguage);
    }

    if (m_engine) {
        m_engine->retranslate();
    }

    if (m_windowKeys) {
        m_windowKeys->retranslate();
    }
    updateTrayMenuTexts();
    emit languageChanged();
    emit hotkeysChanged();
    emit metricsChanged();
    emit captureStateChanged();

    if (m_logger) {
        m_logger->info("Active UI language switched to '{}'.", m_currentLanguage.toStdString());
    }
}

}
