#pragma once

#include "core/UpdatePackage.h"

#include <QDateTime>
#include <QFile>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <functional>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace clipstudio {

// Downloads new releases in the background and stages them next to the
// installation. The staged files are applied on the next start.
class Updater : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool supported READ isSupported CONSTANT)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    Q_PROPERTY(QString newVersion READ newVersion NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY changed)

public:
    struct Options {
        QString appDir;
        QString currentVersion;
        QString releasesUrl;
        std::function<bool()> automatic;
        std::function<bool()> busy;
    };

    explicit Updater(Options options, QObject* parent = nullptr);
    ~Updater() override;

    static bool isInstalledCopy(const QString& appDir);

    bool isSupported() const { return m_supported; }
    // idle, checking, downloading, ready, current, available, error
    QString state() const { return m_state; }
    QString currentVersion() const { return m_options.currentVersion; }
    QString newVersion() const { return m_manifest.version; }
    int progress() const { return m_progress; }

    void start();
    Q_INVOKABLE void check();
    Q_INVOKABLE void openReleasePage() const;

signals:
    void changed();

private:
    void tick();
    void setState(const QString& state);
    void finish(const QString& state);
    void fail(const QString& reason);
    QNetworkReply* get(const QString& url, const update::Range* range = nullptr);
    void handleManifest(const QByteArray& json);
    void handlePlan(const QList<update::FileEntry>& changed, const QList<update::FileEntry>& missing);
    void downloadNext();
    void handleRange(const update::Range& range);
    void registerVersion() const;
    QString partPath() const;

    Options m_options;
    bool m_supported = false;
    QString m_state = QStringLiteral("idle");
    int m_progress = 0;
    update::Manifest m_manifest;
    QList<update::FileEntry> m_changed;
    QList<update::Range> m_ranges;
    qint64 m_totalBytes = 0;
    qint64 m_doneBytes = 0;
    QFile m_part;
    QDateTime m_nextCheck;
    QTimer m_timer;
    QThreadPool m_pool;
    std::atomic<bool> m_cancel{false};
    std::unique_ptr<QNetworkAccessManager> m_network;
};

#ifdef _WIN32
// Applies a staged update and starts the application again. Waits until the
// new version is up and restores the old one if it crashes on startup.
bool hasPendingUpdate();
void applyPendingUpdate(const QString& arguments);
void launchApplication(const QString& arguments);
#endif

}
