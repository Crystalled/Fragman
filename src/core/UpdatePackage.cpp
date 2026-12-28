#include "core/UpdatePackage.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <QVersionNumber>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <filesystem>

#include <monocypher-ed25519.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fragman::update {

namespace {

constexpr qint64 kMaxFileSize = 1024LL * 1024 * 1024;
constexpr qint64 kMaxRangeLength = 32LL * 1024 * 1024;
constexpr int kRenameAttempts = 20;
constexpr int kRenameRetryMs = 100;

constexpr qint64 kMinChunk = 16 * 1024;
constexpr qint64 kMaxChunk = 256 * 1024;
constexpr quint64 kChunkMask = 0xffff;

constexpr qsizetype kKeySize = 32;
constexpr qsizetype kSignatureSize = 64;

#ifdef _WIN32
const QString kStagingName = QStringLiteral(".update");
#else
// Versions from before the new name look for the result of an update here.
const QString kStagingName = QStringLiteral(".clipstudio-update");
#endif
const QString kExecutable = QStringLiteral("Fragman.exe");

QString statePath(const QString& appDir, const char* name)
{
    return QDir(stagingDir(appDir)).filePath(QLatin1String(name));
}

QString readyPath(const QString& appDir) { return statePath(appDir, "ready.json"); }
QString manifestPath(const QString& appDir) { return statePath(appDir, "manifest.json"); }
QString signaturePath(const QString& appDir) { return statePath(appDir, "manifest.sig"); }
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

// Refuses links and directories of other users, and closes those that were left
// readable by older versions.
bool isPrivate(const QString& directory)
{
#ifdef _WIN32
    return QFileInfo(directory).isDir();
#else
    const QByteArray path = QFile::encodeName(directory);
    struct stat info{};
    if (lstat(path.constData(), &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != geteuid() ||
        (info.st_mode & S_IWOTH) != 0) {
        return false;
    }
    return (info.st_mode & 077) == 0 || chmod(path.constData(), 0700) == 0;
#endif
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

// Leaves the original in place where possible, so that it can be replaced in
// a single step and never goes missing.
bool backUp(const QString& from, const QString& to)
{
#ifndef _WIN32
    QDir().mkpath(QFileInfo(to).absolutePath());
    std::error_code ec;
    std::filesystem::create_hard_link(QFileInfo(from).filesystemFilePath(), QFileInfo(to).filesystemFilePath(), ec);
    if (!ec) {
        return true;
    }
#endif
    return moveFile(from, to);
}

bool isVersion(const QString& text)
{
    qsizetype suffix = 0;
    return !QVersionNumber::fromString(text, &suffix).isNull() && suffix == text.size();
}

QByteArray hashBytes(QByteArrayView data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

// Changing this makes the next update download more, but does not break it.
QList<Chunk> splitIntoChunks(const uchar* data, qint64 size, const std::atomic<bool>& cancel)
{
    static const std::array<quint64, 256> gear = []() {
        std::array<quint64, 256> table{};
        quint64 state = 0;
        for (quint64& value : table) {
            state += 0x9e3779b97f4a7c15ULL;
            quint64 z = state;
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
            value = z ^ (z >> 31);
        }
        return table;
    }();

    QList<Chunk> chunks;
    qint64 start = 0;
    quint64 hash = 0;
    for (qint64 i = 0; i < size; ++i) {
        hash = (hash << 1) + gear[data[i]];
        const qint64 length = i + 1 - start;
        if ((length >= kMinChunk && (hash & kChunkMask) == 0) || length == kMaxChunk || i + 1 == size) {
            if (cancel) {
                return {};
            }
            chunks.append({start, length, hashBytes(QByteArrayView(data + start, length))});
            start = i + 1;
        }
    }
    return chunks;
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

bool mayReplace(const Installed& installed, const QString& path)
{
    return installed.image.isEmpty() ? isSafePath(path) : path == installed.image;
}

struct Staged {
    QString version;
    QList<FileEntry> changed;
    QStringList removed;
};

// Everything that decides what gets installed comes from the signed manifest.
std::optional<Staged> readStaged(const Installed& installed, const QString& currentVersion)
{
    if (!isPrivate(stagingDir(installed.dir))) {
        return std::nullopt;
    }
    const QJsonObject ready = readObject(readyPath(installed.dir));
    const SignedManifest source{readFile(manifestPath(installed.dir)), readFile(signaturePath(installed.dir))};
    if (ready.value(QStringLiteral("from")).toString() != currentVersion || !isSigned(source, installed.publicKey)) {
        return std::nullopt;
    }

    Staged staged;
    if (!installed.image.isEmpty()) {
        const auto manifest = ImageManifest::fromJson(source.json);
        if (!manifest) {
            return std::nullopt;
        }
        staged.version = manifest->version;
        staged.changed.append({installed.image, manifest->size, manifest->sha256, 0, 0});
    } else {
        const auto manifest = Manifest::fromJson(source.json);
        if (!manifest) {
            return std::nullopt;
        }
        QSet<QString> changed;
        for (const QJsonValue& path : ready.value(QStringLiteral("changed")).toArray()) {
            changed.insert(path.toString());
        }
        staged.version = manifest->version;
        staged.removed = removedFiles(installed.dir, *manifest);
        for (const FileEntry& entry : manifest->files) {
            if (changed.contains(entry.path)) {
                staged.changed.append(entry);
            }
        }
    }
    return isNewer(staged.version, currentVersion) ? std::optional(staged) : std::nullopt;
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
    if (!isVersion(manifest.version)) {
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

QByteArray ImageManifest::toJson() const
{
    QJsonArray array;
    for (const Chunk& chunk : chunks) {
        array.append(QJsonArray{chunk.length, QString::fromLatin1(chunk.sha256)});
    }
    return QJsonDocument(QJsonObject{
        {QStringLiteral("version"), version},
        {QStringLiteral("size"), size},
        {QStringLiteral("sha256"), QString::fromLatin1(sha256)},
        {QStringLiteral("chunks"), array},
    }).toJson(QJsonDocument::Compact);
}

std::optional<ImageManifest> ImageManifest::fromJson(const QByteArray& json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    ImageManifest manifest;
    manifest.version = root.value(QStringLiteral("version")).toString();
    manifest.size = root.value(QStringLiteral("size")).toInteger(-1);
    manifest.sha256 = root.value(QStringLiteral("sha256")).toString().toLatin1();
    if (!isVersion(manifest.version) || manifest.size <= 0 || manifest.size > kMaxFileSize ||
        manifest.sha256.size() != 64) {
        return std::nullopt;
    }
    qint64 offset = 0;
    for (const QJsonValue& value : root.value(QStringLiteral("chunks")).toArray()) {
        const QJsonArray pair = value.toArray();
        const Chunk chunk{offset, pair.at(0).toInteger(-1), pair.at(1).toString().toLatin1()};
        if (chunk.length <= 0 || chunk.length > manifest.size - offset || chunk.sha256.size() != 64) {
            return std::nullopt;
        }
        offset += chunk.length;
        manifest.chunks.append(chunk);
    }
    if (offset != manifest.size) {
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
        if (part.isEmpty() || part.startsWith(QLatin1Char('.')) || part.endsWith(QLatin1Char('.')) || part.endsWith(QLatin1Char(' '))) {
            return false;
        }
    }
    return !parts.first().startsWith(QStringLiteral("unins"), Qt::CaseInsensitive);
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

QByteArray decodeKey(const QByteArray& text)
{
    const QByteArray key = QByteArray::fromBase64(text.trimmed());
    return key.size() == kKeySize && key.count('\0') != kKeySize ? key : QByteArray();
}

bool isSigned(const SignedManifest& manifest, const QByteArray& publicKey)
{
    const QByteArray signature = QByteArray::fromBase64(manifest.signature.trimmed());
    const auto bytes = [](const QByteArray& data) { return reinterpret_cast<const uint8_t*>(data.constData()); };
    return publicKey.size() == kKeySize && signature.size() == kSignatureSize &&
        crypto_ed25519_check(bytes(signature), bytes(publicKey), bytes(manifest.json),
                             static_cast<size_t>(manifest.json.size())) == 0;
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

bool createImageManifest(const QString& imagePath, const QString& version, const QString& manifestPath, QString* error)
{
    const std::atomic<bool> cancel{false};
    QFile image(imagePath);
    ImageManifest manifest;
    if (image.open(QIODevice::ReadOnly)) {
        if (const uchar* data = image.map(0, image.size())) {
            manifest.version = version;
            manifest.size = image.size();
            manifest.sha256 = hashFile(imagePath);
            manifest.chunks = splitIntoChunks(data, image.size(), cancel);
        }
    }
    const QByteArray json = manifest.toJson();
    if (!ImageManifest::fromJson(json) || !writeFile(manifestPath, json)) {
        if (error) {
            *error = QStringLiteral("cannot describe %1").arg(imagePath);
        }
        return false;
    }
    return true;
}

std::optional<QList<Range>> assembleImage(const QString& sourcePath, const QString& targetPath,
                                          const ImageManifest& manifest, const std::atomic<bool>& cancel)
{
    QFile source(sourcePath);
    QFile target(targetPath);
    QDir().mkpath(QFileInfo(targetPath).absolutePath());
    if (!source.open(QIODevice::ReadOnly) || !target.open(QIODevice::ReadWrite)) {
        return std::nullopt;
    }
    const uchar* sourceData = source.map(0, source.size());
    if (!sourceData) {
        return std::nullopt;
    }
    QHash<QByteArray, Chunk> known;
    for (const Chunk& chunk : splitIntoChunks(sourceData, source.size(), cancel)) {
        known.insert(chunk.sha256, chunk);
    }
    if (cancel) {
        return std::nullopt;
    }

    // A target of the right size is left over from an interrupted download.
    const bool resuming = target.size() == manifest.size;
    if (!resuming && !target.resize(manifest.size)) {
        return std::nullopt;
    }
    QList<Range> missing;
    for (const Chunk& chunk : manifest.chunks) {
        if (cancel || !target.seek(chunk.offset)) {
            return std::nullopt;
        }
        if (resuming && hashBytes(target.read(chunk.length)) == chunk.sha256) {
            continue;
        }
        if (const auto it = known.constFind(chunk.sha256); it != known.cend() && it->length == chunk.length) {
            if (!target.seek(chunk.offset) ||
                target.write(reinterpret_cast<const char*>(sourceData + it->offset), chunk.length) != chunk.length) {
                return std::nullopt;
            }
            continue;
        }
        if (!missing.isEmpty() && missing.last().offset + missing.last().length == chunk.offset) {
            missing.last().length += chunk.length;
        } else {
            missing.append(Range{chunk.offset, chunk.length, {}});
        }
    }
    if (!target.flush()) {
        return std::nullopt;
    }
    return missing;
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

QStringList removedFiles(const QString& appDir, const Manifest& manifest)
{
    QSet<QString> kept;
    for (const FileEntry& entry : manifest.files) {
        kept.insert(entry.path.toLower());
    }
    QStringList removed;
    for (const QString& path : readFileList(appDir)) {
        if (!kept.contains(path.toLower())) {
            removed.append(path);
        }
    }
    return removed;
}

QString stagingDir(const QString& appDir)
{
    return QDir(appDir).filePath(kStagingName);
}

bool openStaging(const QString& appDir)
{
    const QString path = stagingDir(appDir);
    if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink()) {
#ifdef _WIN32
        // The files keep their access rights when they are moved into the app folder.
        QDir().mkdir(path);
#else
        QDir().mkdir(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
#endif
    }
    return isPrivate(path);
}

QString stagedFilePath(const QString& appDir, const QString& path)
{
    return QDir(stagingDir(appDir)).filePath(QStringLiteral("new/") + path);
}

bool markReady(const QString& appDir, const QString& currentVersion, const SignedManifest& manifest,
               const QList<FileEntry>& changed)
{
    QJsonArray paths;
    for (const FileEntry& entry : changed) {
        paths.append(entry.path);
    }
    return openStaging(appDir) && writeFile(manifestPath(appDir), manifest.json) &&
        writeFile(signaturePath(appDir), manifest.signature) &&
        writeFile(readyPath(appDir), QJsonDocument(QJsonObject{
            {QStringLiteral("from"), currentVersion},
            {QStringLiteral("changed"), paths},
        }).toJson());
}

QString readyVersion(const Installed& installed, const QString& currentVersion)
{
    const auto staged = readStaged(installed, currentVersion);
    return staged ? staged->version : QString();
}

bool wasInterrupted(const QString& appDir, const QString& currentVersion)
{
    return isPrivate(stagingDir(appDir)) && QFile::exists(journalPath(appDir)) && !isConfirmed(appDir) &&
        readObject(journalPath(appDir)).value(QStringLiteral("version")).toString() != currentVersion;
}

bool apply(const Installed& installed, const QString& currentVersion)
{
    const QString& appDir = installed.dir;
    const auto staged = readStaged(installed, currentVersion);
    QFile::remove(readyPath(appDir));
    if (!staged) {
        return false;
    }

    const QDir dir(appDir);
    QStringList changed;
    QJsonArray added;
    for (const FileEntry& entry : staged->changed) {
        if (hashFile(stagedFilePath(appDir, entry.path)) != entry.sha256) {
            return false;
        }
        changed.append(entry.path);
        if (!QFile::exists(dir.filePath(entry.path))) {
            added.append(entry.path);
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
            {QStringLiteral("version"), staged->version},
            {QStringLiteral("added"), added},
        }).toJson())) {
        return false;
    }

    bool ok = true;
    for (const QString& path : staged->removed) {
        if (ok && QFile::exists(dir.filePath(path))) {
            ok = moveFile(dir.filePath(path), backupPath(appDir, path));
        }
    }
    for (const QString& path : std::as_const(changed)) {
        if (ok && QFile::exists(dir.filePath(path))) {
            ok = backUp(dir.filePath(path), backupPath(appDir, path));
        }
        ok = ok && moveFile(stagedFilePath(appDir, path), dir.filePath(path));
    }
    if (!ok) {
        rollback(installed, false);
    }
    return ok;
}

bool rollback(const Installed& installed, bool blockVersion)
{
    const QString& appDir = installed.dir;
    if (!isPrivate(stagingDir(appDir))) {
        return false;
    }
    const QJsonObject journal = readObject(journalPath(appDir));
    const QDir dir(appDir);
    // Files in use cannot be overwritten or deleted, only moved out of the way.
    const auto discard = [&](const QString& path) {
        const QString target = QDir(stagingDir(appDir)).filePath(QStringLiteral("discarded/") + path);
        return !QFile::exists(dir.filePath(path)) || moveFile(dir.filePath(path), target);
    };
    bool ok = true;
    for (const QJsonValue& value : journal.value(QStringLiteral("added")).toArray()) {
        const QString path = value.toString();
        ok = (!mayReplace(installed, path) || discard(path)) && ok;
    }

    const QDir backup(QDir(stagingDir(appDir)).filePath(QStringLiteral("old")));
    QStringList paths;
    QDirIterator it(backup.path(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = backup.relativeFilePath(it.next());
        if (mayReplace(installed, path)) {
            paths.append(path);
        }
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
    if (isPrivate(stagingDir(appDir)) &&
        readObject(journalPath(appDir)).value(QStringLiteral("version")).toString() == currentVersion) {
        writeFile(confirmedPath(appDir), currentVersion.toUtf8());
    }
}

bool isConfirmed(const QString& appDir)
{
    return isPrivate(stagingDir(appDir)) && QFile::exists(confirmedPath(appDir));
}

void cleanUp(const QString& appDir)
{
    const QDir staging(stagingDir(appDir));
    if (!isPrivate(staging.path())) {
        return;
    }
    QDir(staging.filePath(QStringLiteral("discarded"))).removeRecursively();
    if (!isConfirmed(appDir)) {
        return;
    }
    QDir(staging.filePath(QStringLiteral("new"))).removeRecursively();
    QFile::remove(staging.filePath(QStringLiteral("download.part")));
    if (QDir(staging.filePath(QStringLiteral("old"))).removeRecursively()) {
        QFile::remove(manifestPath(appDir));
        QFile::remove(signaturePath(appDir));
        QFile::remove(journalPath(appDir));
        QFile::remove(failedPath(appDir));
        QFile::remove(confirmedPath(appDir));
        QDir().rmdir(staging.path());
    }
}

QString failedVersion(const QString& appDir)
{
    return isPrivate(stagingDir(appDir)) ? QString::fromUtf8(readFile(failedPath(appDir))) : QString();
}

}
