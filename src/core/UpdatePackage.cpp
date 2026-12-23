#include "core/UpdatePackage.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <QVersionNumber>
#include <QtEndian>

#include <algorithm>
#include <filesystem>

namespace clipstudio::update {

namespace {

constexpr qint64 kMaxFileSize = 1024LL * 1024 * 1024;
constexpr qint64 kMaxRangeLength = 32LL * 1024 * 1024;
constexpr int kRenameAttempts = 20;
constexpr int kRenameRetryMs = 100;

const QString kStagingName = QStringLiteral(".update");
const QString kExecutable = QStringLiteral("ClipStudio.exe");

QString statePath(const QString& appDir, const char* name)
{
    return QDir(stagingDir(appDir)).filePath(QLatin1String(name));
}

QString readyPath(const QString& appDir) { return statePath(appDir, "ready.json"); }
QString journalPath(const QString& appDir) { return statePath(appDir, "applied.json"); }
QString confirmedPath(const QString& appDir) { return statePath(appDir, "confirmed"); }
QString failedPath(const QString& appDir) { return statePath(appDir, "failed"); }

QString backupPath(const QString& appDir, const QString& path)
{
    return QDir(stagingDir(appDir)).filePath(QStringLiteral("old/") + path);
}

bool writeFile(const QString& path, const QByteArray& data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QJsonObject readObject(const QString& path)
{
    return QJsonDocument::fromJson(readFile(path)).object();
}

// Virus scanners can briefly hold freshly written files, hence the retries.
bool moveFile(const QString& from, const QString& to)
{
    QDir().mkpath(QFileInfo(to).absolutePath());
    for (int attempt = 0; attempt < kRenameAttempts; ++attempt) {
        std::error_code ec;
        std::filesystem::rename(QFileInfo(from).filesystemFilePath(), QFileInfo(to).filesystemFilePath(), ec);
        if (!ec) {
            return true;
        }
        QThread::msleep(kRenameRetryMs);
    }
    return false;
}

QStringList readFileList(const QString& appDir)
{
    QStringList paths;
    const QString text = QString::fromUtf8(readFile(QDir(appDir).filePath(QLatin1String(kFileListName))));
    for (const QString& line : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString path = line.trimmed();
        if (isSafePath(path)) {
            paths.append(path);
        }
    }
    return paths;
}

QStringList toStringList(const QJsonValue& value)
{
    QStringList result;
    for (const QJsonValue& item : value.toArray()) {
        if (isSafePath(item.toString())) {
            result.append(item.toString());
        }
    }
    return result;
}

}

QByteArray Manifest::toJson() const
{
    QJsonArray array;
    for (const FileEntry& entry : files) {
        array.append(QJsonObject{
            {QStringLiteral("path"), entry.path},
            {QStringLiteral("size"), entry.size},
            {QStringLiteral("sha256"), QString::fromLatin1(entry.sha256)},
            {QStringLiteral("offset"), entry.offset},
            {QStringLiteral("length"), entry.length},
        });
    }
    return QJsonDocument(QJsonObject{
        {QStringLiteral("version"), version},
        {QStringLiteral("files"), array},
    }).toJson(QJsonDocument::Compact);
}

std::optional<Manifest> Manifest::fromJson(const QByteArray& json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    Manifest manifest;
    manifest.version = root.value(QStringLiteral("version")).toString();
    qsizetype suffix = 0;
    if (QVersionNumber::fromString(manifest.version, &suffix).isNull() || suffix != manifest.version.size()) {
        return std::nullopt;
    }

    QSet<QString> seen;
    for (const QJsonValue& value : root.value(QStringLiteral("files")).toArray()) {
        const QJsonObject object = value.toObject();
        FileEntry entry;
        entry.path = object.value(QStringLiteral("path")).toString();
        entry.size = object.value(QStringLiteral("size")).toInteger(-1);
        entry.sha256 = object.value(QStringLiteral("sha256")).toString().toLatin1();
        entry.offset = object.value(QStringLiteral("offset")).toInteger(-1);
        entry.length = object.value(QStringLiteral("length")).toInteger(-1);
        if (!isSafePath(entry.path) || seen.contains(entry.path.toLower()) || entry.sha256.size() != 64 ||
            entry.size < 0 || entry.size > kMaxFileSize || entry.offset < 0 ||
            entry.length <= 0 || entry.length > kMaxFileSize) {
            return std::nullopt;
        }
        seen.insert(entry.path.toLower());
        manifest.files.append(entry);
    }
    if (manifest.files.isEmpty()) {
        return std::nullopt;
    }
    return manifest;
}

bool isNewer(const QString& candidate, const QString& current)
{
    return QVersionNumber::fromString(candidate) > QVersionNumber::fromString(current);
}

bool isSafePath(const QString& path)
{
    if (path.isEmpty() || path.contains(QLatin1Char('\\')) || path.contains(QLatin1Char(':'))) {
        return false;
    }
    const QStringList parts = path.split(QLatin1Char('/'));
    for (const QString& part : parts) {
        if (part.isEmpty() || part.endsWith(QLatin1Char('.')) || part.endsWith(QLatin1Char(' '))) {
            return false;
        }
    }
    return parts.first().compare(kStagingName, Qt::CaseInsensitive) != 0 &&
        !parts.first().startsWith(QStringLiteral("unins"), Qt::CaseInsensitive);
}

QByteArray hashFile(const QString& filePath)
{
    QFile file(filePath);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
        return {};
    }
    return hash.result().toHex();
}

bool createPackage(const QString& sourceDir, const QString& version,
                   const QString& packPath, const QString& manifestPath, QString* error)
{
    const auto fail = [error](const QString& message) {
        if (error) {
            *error = message;
        }
        return false;
    };

    const QDir source(sourceDir);
    QStringList paths;
    QDirIterator it(sourceDir, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = source.relativeFilePath(it.next());
        if (path != QLatin1String(kFileListName)) {
            paths.append(path);
        }
    }
    paths.append(QLatin1String(kFileListName));
    paths.sort();
    if (!writeFile(source.filePath(QLatin1String(kFileListName)), paths.join(QLatin1Char('\n')).toUtf8() + '\n')) {
        return fail(QStringLiteral("cannot write the file list"));
    }

    QFile pack(packPath);
    if (!pack.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return fail(pack.errorString());
    }
    Manifest manifest;
    manifest.version = version;
    for (const QString& path : std::as_const(paths)) {
        QFile file(source.filePath(path));
        if (!isSafePath(path) || !file.open(QIODevice::ReadOnly)) {
            return fail(QStringLiteral("cannot pack %1").arg(path));
        }
        const QByteArray data = file.readAll();
        const QByteArray blob = qCompress(data, 9);
        manifest.files.append({path, data.size(),
                               QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex(),
                               pack.pos(), blob.size()});
        if (data.size() != file.size() || pack.write(blob) != blob.size()) {
            return fail(QStringLiteral("cannot pack %1").arg(path));
        }
    }
    if (!pack.flush()) {
        return fail(pack.errorString());
    }

    const QByteArray json = manifest.toJson();
    if (!Manifest::fromJson(json)) {
        return fail(QStringLiteral("invalid version or file set"));
    }
    return writeFile(manifestPath, json) || fail(QStringLiteral("cannot write the manifest"));
}

QList<FileEntry> changedFiles(const QString& appDir, const Manifest& manifest, const std::atomic<bool>& cancel)
{
    QList<FileEntry> changed;
    const QDir dir(appDir);
    for (const FileEntry& entry : manifest.files) {
        if (cancel) {
            return {};
        }
        const QString path = dir.filePath(entry.path);
        if (QFileInfo(path).size() != entry.size || hashFile(path) != entry.sha256) {
            changed.append(entry);
        }
    }
    return changed;
}

QList<Range> planDownload(QList<FileEntry> files)
{
    std::sort(files.begin(), files.end(), [](const FileEntry& a, const FileEntry& b) { return a.offset < b.offset; });
    QList<Range> ranges;
    for (const FileEntry& entry : std::as_const(files)) {
        if (!ranges.isEmpty()) {
            Range& last = ranges.last();
            if (last.offset + last.length == entry.offset && last.length + entry.length <= kMaxRangeLength) {
                last.length += entry.length;
                last.files.append(entry);
                continue;
            }
        }
        ranges.append({entry.offset, entry.length, {entry}});
    }
    return ranges;
}

bool extractFile(const QByteArray& blob, const FileEntry& entry, const QString& targetPath)
{
    if (blob.size() != entry.length || blob.size() < 4 || qFromBigEndian<quint32>(blob.constData()) != entry.size) {
        return false;
    }
    const QByteArray data = qUncompress(blob);
    return data.size() == entry.size &&
        QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() == entry.sha256 &&
        writeFile(targetPath, data);
}

QString stagingDir(const QString& appDir)
{
    return QDir(appDir).filePath(kStagingName);
}

QString stagedFilePath(const QString& appDir, const QString& path)
{
    return QDir(stagingDir(appDir)).filePath(QStringLiteral("new/") + path);
}

bool markReady(const QString& appDir, const QString& currentVersion, const Manifest& manifest, const QList<FileEntry>& changed)
{
    QJsonArray changedArray;
    for (const FileEntry& entry : changed) {
        changedArray.append(QJsonObject{
            {QStringLiteral("path"), entry.path},
            {QStringLiteral("sha256"), QString::fromLatin1(entry.sha256)},
        });
    }

    QSet<QString> kept;
    for (const FileEntry& entry : manifest.files) {
        kept.insert(entry.path.toLower());
    }
    QJsonArray removed;
    for (const QString& path : readFileList(appDir)) {
        if (!kept.contains(path.toLower())) {
            removed.append(path);
        }
    }

    return writeFile(readyPath(appDir), QJsonDocument(QJsonObject{
        {QStringLiteral("version"), manifest.version},
        {QStringLiteral("from"), currentVersion},
        {QStringLiteral("changed"), changedArray},
        {QStringLiteral("removed"), removed},
    }).toJson());
}

QString readyVersion(const QString& appDir, const QString& currentVersion)
{
    const QJsonObject ready = readObject(readyPath(appDir));
    const QString version = ready.value(QStringLiteral("version")).toString();
    if (ready.value(QStringLiteral("from")).toString() != currentVersion || !isNewer(version, currentVersion)) {
        return {};
    }
    return version;
}

bool wasInterrupted(const QString& appDir, const QString& currentVersion)
{
    return QFile::exists(journalPath(appDir)) && !isConfirmed(appDir) &&
        readObject(journalPath(appDir)).value(QStringLiteral("version")).toString() != currentVersion;
}

bool apply(const QString& appDir, const QString& currentVersion)
{
    const QString version = readyVersion(appDir, currentVersion);
    const QJsonObject ready = readObject(readyPath(appDir));
    QFile::remove(readyPath(appDir));
    if (version.isEmpty()) {
        return false;
    }

    const QDir dir(appDir);
    QStringList changed;
    QJsonArray added;
    for (const QJsonValue& value : ready.value(QStringLiteral("changed")).toArray()) {
        const QString path = value.toObject().value(QStringLiteral("path")).toString();
        const QByteArray sha256 = value.toObject().value(QStringLiteral("sha256")).toString().toLatin1();
        if (!isSafePath(path) || hashFile(stagedFilePath(appDir, path)) != sha256) {
            return false;
        }
        changed.append(path);
        if (!QFile::exists(dir.filePath(path))) {
            added.append(path);
        }
    }
    // The executable goes last: until then an interrupted update still starts
    // the old version, which rolls the rest back.
    std::stable_partition(changed.begin(), changed.end(), [](const QString& path) { return path != kExecutable; });

    const QDir staging(stagingDir(appDir));
    QDir(staging.filePath(QStringLiteral("discarded"))).removeRecursively();
    if (!QDir(staging.filePath(QStringLiteral("old"))).removeRecursively()) {
        return false;
    }
    QFile::remove(confirmedPath(appDir));
    if (!writeFile(journalPath(appDir), QJsonDocument(QJsonObject{
            {QStringLiteral("version"), version},
            {QStringLiteral("added"), added},
        }).toJson())) {
        return false;
    }

    bool ok = true;
    for (const QString& path : toStringList(ready.value(QStringLiteral("removed")))) {
        if (ok && QFile::exists(dir.filePath(path))) {
            ok = moveFile(dir.filePath(path), backupPath(appDir, path));
        }
    }
    for (const QString& path : std::as_const(changed)) {
        if (ok && QFile::exists(dir.filePath(path))) {
            ok = moveFile(dir.filePath(path), backupPath(appDir, path));
        }
        ok = ok && moveFile(stagedFilePath(appDir, path), dir.filePath(path));
    }
    if (!ok) {
        rollback(appDir, false);
    }
    return ok;
}

bool rollback(const QString& appDir, bool blockVersion)
{
    const QJsonObject journal = readObject(journalPath(appDir));
    const QDir dir(appDir);
    // Files in use cannot be overwritten or deleted, only moved out of the way.
    const auto discard = [&](const QString& path) {
        const QString target = QDir(stagingDir(appDir)).filePath(QStringLiteral("discarded/") + path);
        return !QFile::exists(dir.filePath(path)) || moveFile(dir.filePath(path), target);
    };
    bool ok = true;
    for (const QString& path : toStringList(journal.value(QStringLiteral("added")))) {
        ok = discard(path) && ok;
    }

    const QDir backup(QDir(stagingDir(appDir)).filePath(QStringLiteral("old")));
    QStringList paths;
    QDirIterator it(backup.path(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        paths.append(backup.relativeFilePath(it.next()));
    }
    for (const QString& path : std::as_const(paths)) {
        ok = discard(path) && moveFile(backup.filePath(path), dir.filePath(path)) && ok;
    }
    if (ok) {
        if (blockVersion) {
            writeFile(failedPath(appDir), journal.value(QStringLiteral("version")).toString().toUtf8());
        }
    }
    QFile::remove(journalPath(appDir));
    return ok;
}

void confirm(const QString& appDir, const QString& currentVersion)
{
    if (readObject(journalPath(appDir)).value(QStringLiteral("version")).toString() == currentVersion) {
        writeFile(confirmedPath(appDir), currentVersion.toUtf8());
    }
}

bool isConfirmed(const QString& appDir)
{
    return QFile::exists(confirmedPath(appDir));
}

void cleanUp(const QString& appDir)
{
    const QDir staging(stagingDir(appDir));
    QDir(staging.filePath(QStringLiteral("discarded"))).removeRecursively();
    if (!isConfirmed(appDir)) {
        return;
    }
    QDir(staging.filePath(QStringLiteral("new"))).removeRecursively();
    if (QDir(staging.filePath(QStringLiteral("old"))).removeRecursively()) {
        QFile::remove(journalPath(appDir));
        QFile::remove(failedPath(appDir));
        QFile::remove(confirmedPath(appDir));
        QDir().rmdir(staging.path());
    }
}

QString failedVersion(const QString& appDir)
{
    return QString::fromUtf8(readFile(failedPath(appDir)));
}

}
