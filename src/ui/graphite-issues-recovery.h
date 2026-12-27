#pragma once
#include <QtCore>
#include "graphite-issue-info.h"
#include "sync-paths.h"
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#endif

// Recovery exports only. No operation in this helper replaces an existing
// file, changes a worktree or submits a write to a server.
namespace GraphiteIssues::Recovery {

constexpr qint64 maxBytes = 64LL * 1024 * 1024;
struct File {
    QString path;
    qint64 size = -1, modified = -1;
    QByteArray digest;
};
struct Server {
    QString objectId;
    qint64 size = -1, modified = -1;
    bool locked = false;
    bool identified() const {
        static const QRegularExpression oid("^[0-9a-fA-F]{40}$");
        return oid.match(objectId).hasMatch();
    }
    bool valid() const {
        return identified() && size >= 0 && size <= maxBytes && modified > 0;
    }
    bool matches(const Server& other) const {
        return valid() && other.valid() && objectId == other.objectId &&
            size == other.size && modified == other.modified && locked == other.locked;
    }
};
inline bool localDrive(const QString& path)
{
    if (!QDir::isAbsolutePath(path) || path.startsWith("//"))
        return false;
#ifdef Q_OS_WIN
    if (path.size() < 3 || path.mid(1, 2) != ":/")
        return false;
    const auto drive = QDir::toNativeSeparators(path.left(3)).toStdWString();
    if (GetDriveTypeW(drive.c_str()) != DRIVE_FIXED)
        return false;
#endif
    return true;
}
inline bool direct(const QFileInfo& info)
{
    if (!info.exists() || info.isSymLink())
        return false;
#ifdef Q_OS_WIN
    const auto file = QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
    const DWORD attr = GetFileAttributesW(file.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE)))
        return false;
#endif
    return SyncPaths::same(info.absoluteFilePath(), info.canonicalFilePath());
}
inline bool safeDirectory(const QString& path)
{
    if (!localDrive(path) || QDir::cleanPath(path) != path || !QFileInfo(path).isDir())
        return false;
    for (QDir dir(path); !dir.isRoot(); ) {
        if (!direct(QFileInfo(dir.absolutePath())) || !dir.cdUp())
            return false;
    }
    return true;
}

struct Location { QString folder, file; };

// Match every name literally, including each parent. Windows normally
// ignores differences in case, which could map a report to the wrong file.
inline Location locate(const QString& root, const QString& relative)
{
    if (!safeDirectory(root))
        return {};
    if (relative.isEmpty())
        return {root, {}};
    if (pathText(relative) != relative)
        return {};
    const auto parts = relative.split('/');
    QString folder = root;
    for (int i = 0; i < parts.size(); ++i) {
        const auto& part = parts.at(i);
        if (!SyncPaths::validFolderName(part))
            return {};
        const bool leaf = i == parts.size() - 1;
        const QDir dir(folder);
        const auto names = dir.entryList({part}, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        if (names.size() != 1 || names.first() != part)
            return leaf ? Location{folder, {}} : Location{};
        const QFileInfo info(dir.filePath(part));
        if (!direct(info) || !SyncPaths::contains(root, info.canonicalFilePath()))
            return {};
        if (leaf)
            return {folder, info.isFile() && info.isReadable() ? info.absoluteFilePath() : QString()};
        if (!info.isDir())
            return {};
        folder = info.absoluteFilePath();
    }
    return {};
}

inline QByteArray hash(const QByteArray& bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

#ifdef Q_OS_WIN
inline bool handleMatches(HANDLE handle, const QString& path)
{
    std::wstring resolved(32768, L'\0');
    const auto n = GetFinalPathNameByHandleW(handle, resolved.data(), DWORD(resolved.size()), FILE_NAME_NORMALIZED);
    if (n == 0 || n >= resolved.size())
        return false;
    auto actual = QDir::fromNativeSeparators(QString::fromWCharArray(resolved.data(), int(n)));
    // Qt may already have removed the Win32 extended path prefix.
    if (actual.startsWith("//?/")) actual.remove(0, 4);
    if (!SyncPaths::same(actual, path))
        return false;
    return true;
}
#endif

inline bool read(const QString& path, File& file, QByteArray& data)
{
    const QFileInfo before(path);
    if (!before.isFile() || !direct(before) || before.size() < 0 || before.size() > maxBytes)
        return false;
    data.clear();
#ifdef Q_OS_WIN
    // Deny concurrent writers and replacement for the duration of this read.
    const auto native = QDir::toNativeSeparators(path).toStdWString();
    HANDLE handle = CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    auto close = qScopeGuard([handle] { CloseHandle(handle); });
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE)) ||
        info.nFileSizeHigh || qint64(info.nFileSizeLow) != before.size())
        return false;
    if (!handleMatches(handle, path)) return false;
    data.resize(before.size());
    DWORD got = 0;
    if (!data.isEmpty() && (!ReadFile(handle, data.data(), DWORD(data.size()), &got, nullptr) ||
                            qint64(got) != before.size()))
        return false;
#else
    QFile source(path);
    if (!source.open(QIODevice::ReadOnly) || (data = source.read(maxBytes + 1)).size() != before.size() ||
        source.error() != QFile::NoError)
        return false;
#endif
    const QFileInfo after(path);
    if (!direct(after) || before.size() != after.size() || before.lastModified() != after.lastModified())
        return false;
    file = {path, before.size(), before.lastModified().toMSecsSinceEpoch(), hash(data)};
    return true;
}

inline bool destinationAllowed(const QString& parent, const QStringList& roots)
{
    if (!safeDirectory(parent) || !QFileInfo(parent).isWritable() || roots.isEmpty())
        return false;
    for (const auto& root : roots) {
        if (root.isEmpty() || !QDir::isAbsolutePath(root) || SyncPaths::contains(root, parent))
            return false;
        const QFileInfo info(root);
        if (info.exists() && (info.canonicalFilePath().isEmpty() || SyncPaths::contains(info.canonicalFilePath(), parent)))
            return false;
    }
    return true;
}

inline bool writeNew(const QString& path, const QByteArray& data)
{
    if (!safeDirectory(QFileInfo(path).absolutePath()) || SyncPaths::occupied(path))
        return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
#ifdef Q_OS_WIN
    // Recheck the opened destination handle before writing any source bytes.
    const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(file.handle()));
    if (!handleMatches(handle, path)) return false;
#endif
    if (file.write(data) != data.size() || !file.flush())
        return false;
#ifdef Q_OS_WIN
    if (!FlushFileBuffers(handle))
        return false;
#endif
    file.close();
    File check;
    QByteArray stored;
    return read(path, check, stored) && stored == data;
}

inline QString newFolderName()
{
    return QStringLiteral("Seafile recovery ") + QDateTime::currentDateTime().toString("yyyy-MM-dd HHmmss ") +
        QUuid::createUuid().toString(QUuid::WithoutBraces).left(10);
}

inline bool allowedName(const QString& name)
{
    static const QRegularExpression shellNames(
        R"(^(?:desktop\.ini|autorun\.inf|thumbs\.db|.*\.(?:lnk|url|scf|search-ms|library-ms))$)",
        QRegularExpression::CaseInsensitiveOption);
    return SyncPaths::validFolderName(name) && !shellNames.match(name).hasMatch();
}

struct Result {
    bool complete = false;
    QString created;
};

// Verify the same selected bytes again before output. The supplied destination
// is always a fresh subdirectory. A partial result remains available for review.
inline Result exportPair(const QString& root, const QString& relative, const File& expected,
                         const Server& server, const QByteArray& bytes, const QByteArray& serverHash,
                         const QString& choice, const QStringList& roots,
                         const QString& parent, const QString& name)
{
    Result result;
    const QString leaf = relative.section('/', -1);
    if ((choice != "local" && choice != "server" && choice != "both") ||
        !server.valid() || bytes.size() != server.size || hash(bytes) != serverHash ||
        !allowedName(leaf) || !SyncPaths::validFolderName(name) || !name.startsWith("Seafile recovery ") ||
        !destinationAllowed(parent, roots) || SyncPaths::contains(root, parent))
        return result;
    const auto location = locate(root, relative);
    File current;
    QByteArray local;
    if (location.file.isEmpty() || location.file != expected.path || !read(location.file, current, local) ||
        current.digest != expected.digest || current.size != expected.size || current.modified != expected.modified)
        return result;

    const auto target = QDir(parent).filePath(name);
    if (!destinationAllowed(parent, roots) || SyncPaths::occupied(target) || !QDir(parent).mkdir(name))
        return result;
    result.created = target;
    auto save = [&](const QString& subdir, const QByteArray& data) {
        if (!destinationAllowed(target, roots) || !QDir(target).mkdir(subdir))
            return false;
        const auto folder = QDir(target).filePath(subdir);
        return destinationAllowed(folder, roots) && writeNew(QDir(folder).filePath(leaf), data);
    };
    if (!save("Original local", local) || !save("Original server", bytes))
        return result;
    if (choice == "both")
        result.complete = save("Chosen local", local) && save("Chosen server", bytes);
    else
        result.complete = save("Chosen", choice == "local" ? local : bytes);
    return result;
}
} // namespace GraphiteIssues::Recovery
