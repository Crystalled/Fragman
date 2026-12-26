#include "core/AppCore.h"
#include "core/ConfigManager.h"
#include "core/FilePicker.h"
#include "core/NativeOsdOverlay.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <algorithm>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#elif defined(__linux__)
#include <QProcess>
#ifdef FRAGMAN_HAS_QT_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QGuiApplication>
#endif
#ifdef FRAGMAN_HAS_QT_MULTIMEDIA
#include <QSoundEffect>
#endif
#endif

namespace fragman {

bool AppCore::isOsdVisible() const { return m_osdVisible; }
QString AppCore::osdTitle() const { return m_osdTitle; }
QString AppCore::osdDetail() const { return m_osdDetail; }
QString AppCore::osdKind() const { return m_osdKind; }

bool AppCore::isNativeOsdActive() const
{
    return m_nativeOsd && m_nativeOsd->isSupported();
}

QString AppCore::osdProgressStyle() const
{
    return m_config ? m_config->osdProgressStyle() : QStringLiteral("ring");
}

bool AppCore::osdGlassEffect() const
{
    return m_config ? m_config->osdGlassEffect() : false;
}

void AppCore::showOsdNotification(const QString& title, const QString& detail, const QString& kind, bool withSound)
{
    if (m_config && !m_config->osdEnabled()) {
        return;
    }

    const int durationMs = m_config ? m_config->osdDurationMs() : 2500;
    m_osdTitle = title;
    m_osdDetail = detail;
    m_osdKind = kind.isEmpty() ? QStringLiteral("info") : kind;
    m_osdVisible = true;
    emit osdChanged();

    if (m_osdTimer) {
        m_osdTimer->start(durationMs);
    }

    if (isNativeOsdActive()) {
        NativeOsdOverlay::ToastSpec spec;
        spec.title = m_osdTitle;
        spec.detail = m_osdDetail;
        spec.kind = m_osdKind;
        spec.progressStyle = m_config ? m_config->osdProgressStyle() : QStringLiteral("ring");
        spec.glassEffect = m_config ? m_config->osdGlassEffect() : false;
        spec.blurLevel = m_config ? m_config->osdBlur() : QStringLiteral("off");
        spec.position = m_config ? m_config->osdPosition() : QStringLiteral("top_right");
        spec.durationMs = durationMs;
        spec.opacityPercent = m_config ? m_config->osdOpacityPct() : 92;
        spec.sizePreset = m_config ? m_config->osdSize() : QStringLiteral("normal");
        spec.fontFamily = m_config ? m_config->fontFamily() : QStringLiteral("Segoe UI");
        m_nativeOsd->showToast(spec);
    }
#if defined(__linux__) && defined(FRAGMAN_HAS_QT_DBUS)
    else if (m_options.enableNativeSystemIntegration && !(m_mainWindow && m_mainWindow->isActive())) {
        // GNOME has no place for our own card.
        QDBusMessage message = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
            QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("Notify"));
        const QVariantMap hints{{QStringLiteral("transient"), true},
                                {QStringLiteral("suppress-sound"), true},
                                {QStringLiteral("desktop-entry"), QGuiApplication::desktopFileName()}};
        message << QStringLiteral("Fragman") << 0U << QStringLiteral("fragman") << m_osdTitle
                << m_osdDetail.toHtmlEscaped() << QStringList() << hints << durationMs;
        QDBusConnection::sessionBus().send(message);
    }
#endif

    if (withSound) {
        playOsdSound();
    }
}

void AppCore::playOsdSound()
{
    if (!m_config || !m_options.enableNativeSystemIntegration) {
        return;
    }
    const QString choice = m_config->osdSound();
    if (choice == QStringLiteral("off")) {
        return;
    }
    const bool ownFile = choice == QStringLiteral("file");
    const QString path = ownFile ? m_config->osdSoundPath() : QStringLiteral(":/sounds/%1.wav").arg(choice);
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        return;
    }
#ifdef _WIN32
    if (ownFile) {
        PlaySoundW(reinterpret_cast<LPCWSTR>(path.utf16()), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
        return;
    }
    // Windows reads the bytes while it plays, so they stay until the sound before is stopped.
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        PlaySoundW(nullptr, nullptr, 0);
        m_osdSoundData = file.readAll();
        PlaySoundW(reinterpret_cast<LPCWSTR>(m_osdSoundData.constData()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }
#elif defined(__linux__)
#ifdef FRAGMAN_HAS_QT_MULTIMEDIA
    auto* effect = findChild<QSoundEffect*>(QStringLiteral("fragman_osd_sound"));
    if (!effect) {
        effect = new QSoundEffect(this);
        effect->setObjectName(QStringLiteral("fragman_osd_sound"));
    }
    effect->setSource(ownFile ? QUrl::fromLocalFile(path) : QUrl(QStringLiteral("qrc") + path));
    effect->play();
#else
    QString playable = path;
    if (!ownFile) {
        const QDir cache(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
        cache.mkpath(QStringLiteral("."));
        playable = cache.filePath(choice + QStringLiteral(".wav"));
        if (!QFileInfo::exists(playable)) {
            QFile::copy(path, playable);
        }
    }
    if (!QProcess::startDetached(QStringLiteral("pw-play"), {playable})) {
        QProcess::startDetached(QStringLiteral("paplay"), {playable});
    }
#endif
#endif
}

void AppCore::dismissOsdNotification()
{
    if (m_nativeOsd) {
        m_nativeOsd->dismiss(false);
    }
    if (!m_osdVisible) {
        return;
    }
    m_osdVisible = false;
    if (m_osdTimer) {
        m_osdTimer->stop();
    }
    emit osdChanged();
}

void AppCore::setOsdEnabled(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdEnabled"), enabled);
    if (!enabled) {
        dismissOsdNotification();
    }
}

void AppCore::setOsdPosition(const QString& position)
{
    if (!m_config) {
        return;
    }
    const QString lower = position.trimmed().toLower();
    const QString normalized = (lower == QStringLiteral("top_left") ||
                                lower == QStringLiteral("bottom_left") ||
                                lower == QStringLiteral("bottom_right"))
        ? lower
        : QStringLiteral("top_right");
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdPosition"), normalized);
}

void AppCore::setOsdDurationMs(int durationMs)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdDurationMs"), std::clamp(durationMs, 800, 10000));
}

void AppCore::setOsdSoundPath(const QString& filePath)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdSoundPath"), filePath.trimmed());
    setOsdSound(filePath.trimmed().isEmpty() ? QStringLiteral("off") : QStringLiteral("file"));
}

void AppCore::setOsdSound(const QString& sound)
{
    if (!m_config) {
        return;
    }
    if (sound == QStringLiteral("file") && m_config->osdSoundPath().isEmpty()) {
        browseOsdSoundFile();
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdSound"), sound);
    playOsdSound();
}

void AppCore::setOsdOpacityPct(int opacityPct)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdOpacityPct"), std::clamp(opacityPct, 40, 100));
}

void AppCore::setOsdSize(const QString& sizePreset)
{
    if (!m_config) {
        return;
    }
    const QString lower = sizePreset.trimmed().toLower();
    const QString normalized = (lower == QStringLiteral("small") || lower == QStringLiteral("large"))
        ? lower
        : QStringLiteral("normal");
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdSize"), normalized);
}

void AppCore::setOsdProgressStyle(const QString& style)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdProgressStyle"), ConfigManager::normalizeOsdProgressStyle(style));
}

void AppCore::setOsdOnScreenshot(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdOnScreenshot"), enabled);
}

void AppCore::setOsdBlur(const QString& level)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdBlur"), ConfigManager::normalizeOsdBlur(level));
}

void AppCore::setOsdGlassEffect(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdGlassEffect"), enabled);
}

void AppCore::browseOsdSoundFile()
{
    if (!m_config) {
        return;
    }
    file_picker::open(this, m_mainWindow,
                      {tr("Bildirim Sesi Seç (.wav)"), m_config->osdSoundPath(), tr("Ses dosyaları"), QStringLiteral("*.wav")},
                      [this](const QString& path) { setOsdSoundPath(path); });
}

void AppCore::testOsdNotification(bool withSound)
{
    ++m_osdShowcaseGeneration;
    const int sec = m_config ? m_config->currentReplaySec() : 60;
    showOsdNotification(
        tr("Anlık Tekrar açık"),
        tr("Son %1 sn").arg(sec),
        QStringLiteral("replay"),
        withSound);
}

void AppCore::testOsdShowcase()
{
    struct Sample {
        QString title;
        QString detail;
        QString kind;
    };
    const QList<Sample> samples{
        {tr("Klip kaydedildi"), tr("Son %1 sn").arg(60) + QStringLiteral(" · Valorant.mp4"), QStringLiteral("clip")},
        {tr("Ekran görüntüsü kaydedildi"), QStringLiteral("2560×1440 · PNG"), QStringLiteral("screenshot")},
        {tr("Kayıt başladı"), QStringLiteral("NVENC HEVC · 60 FPS"), QStringLiteral("record")},
        {tr("Yer imi eklendi"), QString(), QStringLiteral("bookmark")},
        {tr("Dışa aktarma tamamlandı"), QString(), QStringLiteral("success")},
        {tr("Disk alanı azalıyor"), tr("%1 GB boş alan kaldı").arg(12), QStringLiteral("warning")},
        {tr("Dışa aktarma hatası"), tr("Kodlayıcı başlatılamadı"), QStringLiteral("error")},
        {tr("Anlık Tekrar kapalı"), QString(), QStringLiteral("replay_off")},
    };

    const quint64 generation = ++m_osdShowcaseGeneration;
    constexpr int kStepMs = 1700;
    for (int i = 0; i < samples.size(); ++i) {
        const Sample sample = samples.at(i);
        QTimer::singleShot(i * kStepMs, this, [this, generation, sample]() {
            if (generation != m_osdShowcaseGeneration) {
                return;
            }
            showOsdNotification(sample.title, sample.detail, sample.kind);
        });
    }
}

}
