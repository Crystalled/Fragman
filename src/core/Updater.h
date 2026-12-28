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

namespace fragman {

// Downloads new releases in the background and stages them next to the
// installation. The staged files are applied on the next start.
class Updater : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool supported READ isSupported CONSTANT)
    Q_PROPERTY(bool selfUpdating READ isSelfUpdating CONSTANT)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    Q_PROPERTY(QString newVersion READ newVersion NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY changed)

public:
    struct Installation {
        enum class Kind {
            Unknown,
            Files,    // installed by the Windows setup, updated file by file
            Image,    // an AppImage, replaced as a whole
            Package,  // owned by a package manager, only notifies
        };
        Kind kind = Kind::Unknown;
        QString dir;
        QString image;

        static Installation detect();
    };

    struct Options {
        Installation installation;
        QString currentVersion;
        QString releasesUrl;
        QByteArray publicKey;
        std::function<bool()> automatic;
        std::function<bool()> busy;
    };

    explicit Updater(Options options, QObject* parent = nullptr);
    ~Updater() override;

    bool isSupported() const { return m_options.installation.kind != Installation::Kind::Unknown; }
    bool isSelfUpdating() const
    {
        return m_options.installation.kind != Installation::Kind::Package && !m_options.publicKey.isEmpty();
    }
    // idle, checking, downloading, ready, current, available, error
    QString state() const { return m_state; }
    QString currentVersion() const { return m_options.currentVersion; }
    QString newVersion() const { return m_newVersion; }
    int progress() const { return m_progress; }

    void start();
    Q_INVOKABLE void check();
    Q_INVOKABLE void openReleasePage() const;

signals:
    void changed();

private:
    void confirmStart();
    void tick();
    void setState(const QString& state);
    void finish(const QString& state);
    void fail(const QString& reason);
    QNetworkReply* get(const QString& url, const update::Range* range = nullptr);
    void getManifest(const QString& url, const std::function<void(const QByteArray&)>& handle);
    void handleManifest(const QByteArray& json);
    void handleSignature(const QByteArray& signature);
    QString manifestName() const;
    update::Installed installed() const;
    void prepareFiles(const update::Manifest& manifest);
    void prepareImage(const update::ImageManifest& manifest);
    void startDownload(const QList<update::Range>& ranges);
    void finishImage();
    void downloadNext();
    void handleRange(const update::Range& range);
    void registerVersion() const;
    bool isImage() const { return m_options.installation.kind == Installation::Kind::Image; }
    QString appDir() const { return m_options.installation.dir; }
    QString partPath() const;

    Options m_options;
    QString m_state = QStringLiteral("idle");
    int m_progress = 0;
    QString m_newVersion;
    update::SignedManifest m_manifest;
    update::FileEntry m_image;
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

// Applies a staged update and starts the application again. Waits until the
// new version is up and restores the old one if it crashes on startup.
bool hasPendingUpdate();
void applyPendingUpdate(const QStringList& arguments);
void launchApplication(const QStringList& arguments);

}
