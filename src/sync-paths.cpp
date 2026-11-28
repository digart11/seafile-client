#include "sync-paths.h"

#ifdef Q_OS_WIN
#include <QVarLengthArray>
#include <windows.h>
#endif

namespace {

#ifdef Q_OS_WIN
QString withoutWindowsPrefix(const QString& path)
{
    if (path.startsWith("//?/UNC/", Qt::CaseInsensitive))
        return "//" + path.mid(8);
    if (path.startsWith("//?/") && path.size() >= 7 && path.at(5) == ':')
        return path.mid(4);
    return path;
}
#endif

QString canonicalDirectoryOrFile(const QFileInfo& info)
{
#ifdef Q_OS_WIN
    // QFileInfo can retain the apparent path of an NTFS junction. Open the
    // target itself to obtain the same path for a junction and its real target.
    const QString native = QDir::toNativeSeparators(info.absoluteFilePath());
    const QString extended = native.startsWith("\\\\") ?
        QStringLiteral("\\\\?\\UNC\\") + native.mid(2) : QStringLiteral("\\\\?\\") + native;
    const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(extended.utf16()), 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        QVarLengthArray<wchar_t, MAX_PATH> buffer(MAX_PATH);
        DWORD length = GetFinalPathNameByHandleW(handle, buffer.data(), DWORD(buffer.size()), FILE_NAME_NORMALIZED);
        if (length >= DWORD(buffer.size())) {
            buffer.resize(length);
            length = GetFinalPathNameByHandleW(handle, buffer.data(), DWORD(buffer.size()), FILE_NAME_NORMALIZED);
        }
        CloseHandle(handle);
        if (length && length < DWORD(buffer.size())) {
            const QString path = withoutWindowsPrefix(QDir::fromNativeSeparators(
                QString::fromWCharArray(buffer.constData(), length)));
            if (!path.startsWith("//?/"))
                return path;
        }
    }
#endif
    return info.canonicalFilePath();
}

}

QString SyncPaths::resolved(const QString& path)
{
    QString absolute = QDir::fromNativeSeparators(path);
#ifdef Q_OS_WIN
    absolute = withoutWindowsPrefix(absolute);
    if (absolute.startsWith("//?/") || absolute.startsWith("//./") ||
        (absolute.startsWith('/') && !absolute.startsWith("//")))
        return {};
#endif
    if (!QDir::isAbsolutePath(absolute) || absolute.contains(QChar::Null) ||
        !QFileInfo(absolute).isNativePath())
        return {};
    absolute = QDir::cleanPath(absolute);
    QFileInfo info(absolute);
    QStringList missing;
    QString canonical = canonicalDirectoryOrFile(info);
    while (canonical.isEmpty()) {
        const QString parent = info.absolutePath();
        if (parent == info.absoluteFilePath() || info.fileName().isEmpty())
            return absolute;
        missing.prepend(info.fileName());
        info.setFile(parent);
        canonical = canonicalDirectoryOrFile(info);
    }
    return missing.isEmpty() ? canonical : QDir(canonical).filePath(missing.join('/'));
}
