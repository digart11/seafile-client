#pragma once
#include "graphite-issues.h"
#include "graphite-issues-recovery.h"

namespace GraphiteIssues {

inline bool pendingItem(const Library& repo, const QJsonObject& row,
                        const QString& recovery, Item& item)
{
    const auto relative = row["path"].toString();
    const auto operation = row["operation"].toString();
    if (relative.isEmpty() || pathText(relative) != relative ||
        (operation != "update" && operation != "delete") || !row["blocked"].isBool())
        return false;
    item = reported(SYNC_ERROR_ID_CHECKOUT_FILE, repo.name, relative, repo.id, -1,
                    QDateTime::currentSecsSinceEpoch());
    item.history = false;
    item.pending = true;
    item.operation = operation;
    item.blocked = row["blocked"].toBool();
    item.fileId = row["file_id"].toString();
    if (QDir::isAbsolutePath(repo.root))
        item.fullPath = QDir(repo.root).filePath(item.path);
    const auto saved = QDir::fromNativeSeparators(row["recovery_dir"].toString());
    if (!saved.isEmpty() && SyncPaths::same(saved, recovery)) item.recoveryDir = recovery;
    item.state = item.blocked ? tr("Needs a decision") : tr("Waiting for local checkout");
    item.kind = operation == "delete" ? tr("Pending removal") : tr("Pending replacement");
    item.serverVersion = operation == "delete" ? tr("Incoming removal")
        : tr("Incoming file ID  %1").arg(item.fileId);
    if (operation == "delete") {
        item.why = tr("A removal from the server has not been applied on this device.");
        item.next = tr("Preserve your local file before closing its editor. Check the library and refresh.");
    } else if (item.blocked) {
        item.why = tr("An incoming version cannot replace the current file safely. A recovery copy or an earlier failed checkout needs review.");
        item.next = tr("Save open work and review the files, including any .sbak. Keep your own copies or preserve all versions before applying the incoming file.");
    } else {
        item.why = tr("An incoming version is still waiting to be written on this device.");
        item.next = tr("Close any editor holding the file. Refresh after the next retry. Do not remove recovery files.");
    }
    return true;
}

inline CopyScan scanCopies(const QList<Library>& libraries)
{
    // Run only when Issues opens or is explicitly refreshed. Never traverse a
    // linked subtree, start a hydration or use a matched name for a write.
    static const QRegularExpression marker(
        R"(\((?:SFConflict\s+[^)]+|[^)]*conflicted copy[^)]*)\))",
        QRegularExpression::CaseInsensitiveOption);
    CopyScan result;
    for (const auto& repo : libraries) {
        if (!Recovery::safeDirectory(repo.root)) { result.partial = true; continue; }
        QStringList stack{repo.root};
        while (!stack.isEmpty()) {
            if (QThread::currentThread()->isInterruptionRequested()) return {};
            const QDir dir(stack.takeLast());
            if (!dir.isReadable() || !Recovery::direct(QFileInfo(dir.absolutePath()))) {
                result.partial = true;
                continue;
            }
            const auto entries = dir.entryInfoList(QDir::AllEntries | QDir::Hidden |
                QDir::System | QDir::NoDotAndDotDot, QDir::NoSort);
            for (const auto& file : entries) {
                if (QThread::currentThread()->isInterruptionRequested()) return {};
                if (file.isDir()) {
                    if (Recovery::direct(file)) stack << file.absoluteFilePath();
                    else result.partial = true;
                    continue;
                }
                if (!marker.match(file.fileName()).hasMatch() || !file.isFile() || !Recovery::direct(file))
                    continue;
                const auto relative = QDir(repo.root).relativeFilePath(file.absoluteFilePath());
                if (pathText(relative) != relative) { result.partial = true; continue; }
                Item item = reported(SYNC_ERROR_ID_CONFLICT, repo.name, relative, repo.id, -1,
                                     QDateTime::currentSecsSinceEpoch());
                item.history = false;
                item.existingCopy = true;
                item.fullPath = file.absoluteFilePath();
                item.state = tr("Present on this device");
                item.kind = tr("Existing conflict copy");
                item.why = tr("This file has a conflict-copy name. Its presence alone does not prove an active sync failure.");
                item.next = tr("Save a private copy and compare it with the original before making any changes.");
                result.items << item;
            }
        }
    }
    return result;
}

namespace Recovery {

struct PendingFiles {
    QString local, backup;
    bool valid() const { return !local.isEmpty() && !backup.isEmpty(); }
};

// Bind the decision to exact bytes, including files larger than the in-memory
// comparison limit. A read failure must never look like an absent file.
inline QString pendingDigest(const QString& root, const QString& relative)
{
    const auto location = locate(root, relative);
    if (location.folder.isEmpty()) return {};
    if (location.file.isEmpty()) {
        const auto path = QDir(root).filePath(relative);
#ifdef Q_OS_WIN
        const auto wide = QDir::toNativeSeparators(path).toStdWString();
        if (GetFileAttributesW(wide.c_str()) == INVALID_FILE_ATTRIBUTES &&
            GetLastError() == ERROR_FILE_NOT_FOUND) return "-";
#else
        if (!SyncPaths::occupied(path)) return "-";
#endif
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray chunk(256 * 1024, Qt::Uninitialized);
#ifdef Q_OS_WIN
    const auto native = QDir::toNativeSeparators(location.file).toStdWString();
    HANDLE handle = CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    auto close = qScopeGuard([handle] { CloseHandle(handle); });
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE)) ||
        !handleMatches(handle, location.file)) return {};
    DWORD got = 0;
    quint64 total = 0;
    do {
        if (!ReadFile(handle, chunk.data(), DWORD(chunk.size()), &got, nullptr)) return {};
        hash.addData(QByteArrayView(chunk.constData(), got));
        total += got;
    } while (got);
    if (total != ((quint64(info.nFileSizeHigh) << 32) | info.nFileSizeLow)) return {};
#else
    QFile source(location.file);
    if (!source.open(QIODevice::ReadOnly) || !hash.addData(&source)) return {};
#endif
    return QString::fromLatin1(hash.result().toHex());
}

// Explicit copy-only alternative, using the existing bounded, verified writer.
// No input is moved. Use distinct folders and preserve the original names.
inline Result exportDiskCopies(const QString& root, const QString& relative, bool copyBackup,
                               const QStringList& roots, const QString& parent)
{
    Result result;
    const auto leaf = relative.section('/', -1);
    if (!allowedName(leaf) || !destinationAllowed(parent, roots) || SyncPaths::contains(root, parent))
        return result;
    const auto name = newFolderName();
    const auto target = QDir(parent).filePath(name);
    const QStringList paths = copyBackup ? QStringList{relative, relative + ".sbak"} : QStringList{relative};
    for (const auto& path : paths) {
        const auto location = locate(root, path);
        if (location.file.isEmpty() && pendingDigest(root, path) == "-") continue;
        File check;
        QByteArray contents;
        if (location.file.isEmpty() || !read(location.file, check, contents)) return result;
        if (result.created.isEmpty()) {
            if (!destinationAllowed(parent, roots) || !QDir(parent).mkdir(name)) return result;
            result.created = target;
        }
        if (!destinationAllowed(target, roots) || !writeNew(QDir(target).filePath(path.section('/', -1)), contents))
            return result;
    }
    result.complete = !result.created.isEmpty();
    return result;
}
} // namespace Recovery
} // namespace GraphiteIssues
