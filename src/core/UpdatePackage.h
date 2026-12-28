#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <optional>

namespace fragman::update {

inline constexpr char kFileListName[] = "files.txt";

struct FileEntry {
    QString path;
    qint64 size = 0;
    QByteArray sha256;
    qint64 offset = 0;
    qint64 length = 0;
};

struct Manifest {
    QString version;
    QList<FileEntry> files;

    QByteArray toJson() const;
    static std::optional<Manifest> fromJson(const QByteArray& json);
};

struct Chunk {
    qint64 offset = 0;
    qint64 length = 0;
    QByteArray sha256;
};

// Describes a single-file release such as an AppImage. Chunk boundaries follow
// the content, so unchanged parts are found again even when they have moved.
struct ImageManifest {
    QString version;
    qint64 size = 0;
    QByteArray sha256;
    QList<Chunk> chunks;

    QByteArray toJson() const;
    static std::optional<ImageManifest> fromJson(const QByteArray& json);
};

// Proves that a manifest comes from the project and not only from its server.
struct SignedManifest {
    QByteArray json;
    QByteArray signature;
};

struct Installed {
    QString dir;
    QString image;  // the file name when a single file is replaced as a whole
    QByteArray publicKey;
};

struct Range {
    qint64 offset = 0;
    qint64 length = 0;
    QList<FileEntry> files;
};

bool isNewer(const QString& candidate, const QString& current);
bool isSafePath(const QString& path);
QByteArray hashFile(const QString& filePath);

// Both are 32 and 64 bytes in base64. An unset key has no valid signature.
QByteArray decodeKey(const QByteArray& text);
bool isSigned(const SignedManifest& manifest, const QByteArray& publicKey);

// Packs every file under sourceDir as an independently compressed blob, so
// clients can fetch single files with HTTP range requests.
bool createPackage(const QString& sourceDir, const QString& version,
                   const QString& packPath, const QString& manifestPath, QString* error);

bool createImageManifest(const QString& imagePath, const QString& version, const QString& manifestPath, QString* error);

QList<FileEntry> changedFiles(const QString& appDir, const Manifest& manifest, const std::atomic<bool>& cancel);
QList<Range> planDownload(QList<FileEntry> files);
bool extractFile(const QByteArray& blob, const FileEntry& entry, const QString& targetPath);
QStringList removedFiles(const QString& appDir, const Manifest& manifest);

// Builds targetPath from the parts sourcePath already has and returns the
// ranges that still have to be downloaded into it.
std::optional<QList<Range>> assembleImage(const QString& sourcePath, const QString& targetPath,
                                          const ImageManifest& manifest, const std::atomic<bool>& cancel);

// Everything below works on a hidden directory in appDir. Files are swapped by
// renaming, which Windows allows even while they are loaded. The directory is
// ignored when another user could have put something into it.
bool openStaging(const QString& appDir);
QString stagingDir(const QString& appDir);
QString stagedFilePath(const QString& appDir, const QString& path);
bool markReady(const QString& appDir, const QString& currentVersion, const SignedManifest& manifest,
               const QList<FileEntry>& changed);
QString readyVersion(const Installed& installed, const QString& currentVersion);
bool wasInterrupted(const QString& appDir, const QString& currentVersion);
bool apply(const Installed& installed, const QString& currentVersion);
bool rollback(const Installed& installed, bool blockVersion);
void confirm(const QString& appDir, const QString& currentVersion);
bool isConfirmed(const QString& appDir);
void cleanUp(const QString& appDir);
QString failedVersion(const QString& appDir);

}
