#ifndef SEAFILE_LIBRARY_ROOT_ICON_H
#define SEAFILE_LIBRARY_ROOT_ICON_H

// Internal, Windows-only filesystem transaction. Kept independent of the
// daemon/UI so tests exercise the production code against temporary folders.
#include <QtCore>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#include <shellapi.h>
#include <shlobj.h>

namespace LibraryRootIcon {
inline bool fail(QString *error, const QString& message)
{
    if (error) *error = message;
    return false;
}
inline QByteArray encode(const QString& text)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << quint16(0xfeff);
    for (QChar c : text) stream << quint16(c.unicode());
    return bytes;
}
inline QString installedIconPath()
{
    return QDir::toNativeSeparators(QDir(QCoreApplication::applicationDirPath()).filePath("sea.ico"));
}
inline QByteArray iconIni(const QByteArray& old, const QString& installed)
{
    if (!QDir::isAbsolutePath(installed) || installed.contains('\r') || installed.contains('\n')) return {};
    if (old.isEmpty())
        return encode("; Seafile library root icon v1\r\n[.ShellClassInfo]\r\n"
                      "IconResource=" + installed + ",0\r\n");
    if (old.size() % 2 || !old.startsWith(QByteArray::fromHex("fffe"))) return {};
    QString text;
    QDataStream stream(old);
    stream.setByteOrder(QDataStream::LittleEndian);
    quint16 unit;
    stream >> unit;
    while (!stream.atEnd()) { stream >> unit; text += QChar(unit); }
    QStringList lines = text.split('\n');
    bool shell = false;
    int sections = 0, resources = 0, files = 0, indices = 0;
    for (QString& line : lines) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith('[')) {
            shell = trimmed.compare("[.ShellClassInfo]", Qt::CaseInsensitive) == 0;
            if (shell) ++sections;
        }
        if (!shell || trimmed.startsWith(';')) continue;
        const QString key = trimmed.section('=', 0, 0).trimmed();
        const QString ending = line.endsWith('\r') ? "\r" : "";
        if (key.compare("IconResource", Qt::CaseInsensitive) == 0) {
            ++resources;
            line = "IconResource=" + installed + ",0" + ending;
        } else if (key.compare("IconFile", Qt::CaseInsensitive) == 0) {
            ++files; line = "IconResource=" + installed + ",0" + ending;
        } else if (key.compare("IconIndex", Qt::CaseInsensitive) == 0) {
            ++indices; line.clear();
        }
    }
    if (sections != 1 || !((resources == 1 && files == 0 && indices == 0) ||
                              (resources == 0 && files == 1 && indices == 1))) return {};
    return encode(lines.join('\n'));
}
inline bool validIcon(const QByteArray& bytes)
{
    if (bytes.size() < 22 || bytes.left(4) != QByteArray::fromHex("00000100")) return false;
    auto word = [&](int at) { return quint32(quint8(bytes[at])) | (quint32(quint8(bytes[at+1])) << 8); };
    auto dword = [&](int at) { return word(at) | (word(at+2) << 16); };
    const quint32 count = word(4), table = 6 + count * 16;
    if (!count || table > quint32(bytes.size())) return false;
    for (quint32 i = 0; i < count; ++i) {
        const quint32 size = dword(6 + i*16 + 8), offset = dword(6 + i*16 + 12);
        if (!size || offset < table || quint64(offset) + size > quint64(bytes.size())) return false;
        HICON decoded = CreateIconFromResourceEx(
            reinterpret_cast<PBYTE>(const_cast<char *>(bytes.constData() + offset)),
            size, TRUE, 0x00030000, 0, 0, LR_DEFAULTCOLOR);
        if (!decoded) return false;
        DestroyIcon(decoded);
    }
    return true;
}
inline bool read(const QString& path, QByteArray *bytes, bool *exists, QString *error)
{
    const DWORD attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()));
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        const DWORD code = GetLastError();
        *exists = false; bytes->clear();
        return (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) ||
            fail(error, "Cannot inspect library icon metadata.");
    }
    if (attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
        return fail(error, "Library icon metadata is a link or directory; it was preserved.");
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16*1024*1024)
        return fail(error, "Cannot read library icon metadata safely.");
    *exists = true; *bytes = file.readAll();
    return file.error() == QFileDevice::NoError || fail(error, "Could not read library icon metadata.");
}
inline bool replace(const QString& path, const QByteArray& expected, bool existed,
                    const QByteArray& bytes, QString *error)
{
    // Stage and flush before touching a working file. MoveFileEx without
    // REPLACE_EXISTING makes initial publication fail if another file appeared.
    QString temporary;
    {
        QTemporaryFile staged(QFileInfo(path).absolutePath() + "/.seafile-icon-XXXXXX.tmp");
        if (!staged.open() || staged.write(bytes) != bytes.size() || !staged.flush() ||
            !FlushFileBuffers(reinterpret_cast<HANDLE>(_get_osfhandle(staged.handle()))))
            return fail(error, "Cannot stage library icon metadata; the previous files were preserved.");
        temporary = QDir::toNativeSeparators(staged.fileName());
        staged.setAutoRemove(false);
        // QTemporaryFile::close can retain its OS handle. Destroy the staging
        // object before the Windows rename, which requires delete sharing.
    }
    struct Cleanup { QString path; ~Cleanup() { QFile::remove(path); } } cleanup{temporary};
    QByteArray current; bool present;
    if (!read(path, &current, &present, error)) return false;
    if (present && current == bytes) return true;
    if (present != existed || (present && current != expected))
        return fail(error, "Library icon metadata changed outside Seafile; it was preserved.");
    const DWORD attrs = present ? GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16())) : FILE_ATTRIBUTE_NORMAL;
    if (present && !SetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()), FILE_ATTRIBUTE_NORMAL))
        return fail(error, "Cannot prepare managed library icon metadata for replacement.");
    if (!MoveFileExW(reinterpret_cast<LPCWSTR>(temporary.utf16()), reinterpret_cast<LPCWSTR>(path.utf16()),
                     MOVEFILE_WRITE_THROUGH | (present ? MOVEFILE_REPLACE_EXISTING : 0))) {
        if (present) SetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()), attrs);
        return fail(error, "Cannot publish library icon metadata; recovery records were retained.");
    }
    if (present && !SetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()), attrs))
        return fail(error, "Library icon saved; attribute recovery is required.");
    return true;
}
inline bool attributes(const QString& path, DWORD required, bool *changed, QString *error)
{
    const DWORD attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()));
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
        return fail(error, "Cannot inspect library icon attributes safely.");
    if ((attrs & required) == required) return true;
    if (!SetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()), (attrs & ~FILE_ATTRIBUTE_NORMAL) | required))
        return fail(error, "Cannot apply library icon attributes; recovery records were retained.");
    *changed = true;
    return true;
}
inline bool installedIconWorks(QString *error)
{
    const QString iconPath = installedIconPath();
    // Deployment supplies this single file beside the executable. Runtime never
    // copies icons into a library (or silently writes the installation folder).
    QByteArray icon; bool exists;
    if (!read(iconPath, &icon, &exists, error)) return false;
    if (!exists || !validIcon(icon)) return fail(error, "The installed sea.ico is missing or corrupt; the previous customization was preserved.");
    HICON extracted = nullptr;
    if (ExtractIconExW(reinterpret_cast<LPCWSTR>(iconPath.utf16()), 0, &extracted, nullptr, 1) != 1 || !extracted)
        return fail(error, "Windows cannot load the installed sea.ico; the previous customization was preserved.");
    DestroyIcon(extracted);
    return true;
}
inline bool applyNativeIcon(const QString& root, const QString& iconPath,
                            bool *changed, QString *error)
{
    const QString nativeRoot = QDir::toNativeSeparators(root);
    const auto folder = reinterpret_cast<LPCWSTR>(nativeRoot.utf16());
    std::wstring icon = iconPath.toStdWString();
    const DWORD original = GetFileAttributesW(folder);
    if (original == INVALID_FILE_ATTRIBUTES || (original & FILE_ATTRIBUTE_REPARSE_POINT))
        return fail(error, "Cannot inspect library icon attributes safely.");

    SHFOLDERCUSTOMSETTINGS settings = {};
    settings.dwSize = sizeof(settings);
    settings.dwMask = FCSM_ICONFILE;
    settings.pszIconFile = &icon[0];
    settings.iIconIndex = 0;

    const HRESULT hr = SHGetSetFolderCustomSettings(
        &settings, folder, FCS_FORCEWRITE);

    // The shell may clear the System bit when marking the folder ReadOnly.
    if ((original & FILE_ATTRIBUTE_SYSTEM) &&
        !attributes(nativeRoot, FILE_ATTRIBUTE_SYSTEM, changed, error))
        return false;
    if (FAILED(hr))
        return fail(error, "Windows could not apply the library folder icon.");

    SHChangeNotify(SHCNE_UPDATEITEM,
                   SHCNF_PATHW | SHCNF_FLUSH,
                   folder, nullptr);
    return true;
}

inline bool apply(const QString& root, QSettings& settings,
                  const QString& key, const QString& lockPath, bool *changed, QString *error)
{
    *changed = false;
    const QString iconPath = installedIconPath();
    if (!installedIconWorks(error)) return false;
    QLockFile lock(lockPath);
    if (!lock.tryLock(0)) return fail(error, "Another library icon update is in progress.");
    settings.sync();
    if (settings.status() != QSettings::NoError) return fail(error, "Cannot access icon recovery settings.");
    const QString iniPath = QDir::toNativeSeparators(QDir(root).filePath("desktop.ini"));
    QByteArray ini; bool hasIni;
    if (!read(iniPath, &ini, &hasIni, error)) return false;
    const QVariantMap oldPending = settings.value(key + "libraryPending").toMap();
    QVariantMap pending = settings.value(key + "libraryInstalledPending").toMap();
    QVariantList previous = settings.value(key + "libraryPreviousInis").toList();
    auto remember = [&](const QByteArray& bytes) {
        if (!bytes.isEmpty() && !previous.contains(QVariant(bytes))) previous.append(bytes);
    };
    remember(settings.value(key + "iniBytes").toByteArray());
    remember(settings.value(key + "libraryLegacyIni").toByteArray());
    // Complete interrupted portable transactions by superseding their INI,
    // never by recreating their root-level icon. Only exact journal snapshots
    // are accepted; marker comments or matching icon bytes are not ownership.
    if (oldPending.value("hadIni").toBool()) remember(oldPending.value("oldIni").toByteArray());
    remember(oldPending.value("newIni").toByteArray());
    if (!pending.isEmpty()) {
        const QByteArray old = pending.value("oldIni").toByteArray(), next = pending.value("newIni").toByteArray();
        if (next.isEmpty() || (hasIni ? (ini != old && ini != next) : pending.value("hadIni").toBool()))
            return fail(error, "desktop.ini changed outside Seafile; recovery stopped without overwriting it.");
        remember(old); remember(next);
    }
    if (hasIni && !previous.contains(QVariant(ini)))
        return fail(error, "An unrelated or modified desktop.ini was preserved.");
    const QByteArray nextIni = iconIni(ini, iconPath);
    if (nextIni.isEmpty()) return fail(error, "Managed desktop.ini has an unsupported format; it was preserved.");
    if (pending.isEmpty() && oldPending.isEmpty() && hasIni && ini == nextIni &&
        settings.value(key + "iniBytes").toByteArray() == ini && settings.value(key + "iconPath").toString() == iconPath)
        return attributes(iniPath, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM, changed, error) &&
            attributes(root, FILE_ATTRIBUTE_READONLY, changed, error);
    pending = {{"oldIni", ini}, {"hadIni", hasIni}, {"newIni", nextIni}};
    remember(ini);
    settings.setValue(key + "libraryInstalledPending", pending);
    settings.setValue(key + "libraryPreviousInis", previous);
    if (!settings.contains(key + "wasReadOnly")) {
        const DWORD attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(root.utf16()));
        if (attrs == INVALID_FILE_ATTRIBUTES) return fail(error, "Cannot read library root attributes.");
        settings.setValue(key + "wasReadOnly", bool(attrs & FILE_ATTRIBUTE_READONLY));
    }
    settings.sync();
    if (settings.status() != QSettings::NoError) return fail(error, "Cannot save icon recovery metadata; no files were changed.");
    if (!hasIni || ini != nextIni) {
        if (!replace(iniPath, ini, hasIni, nextIni, error)) return false;
        *changed = true;
    }
    if (!attributes(iniPath, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM, changed, error) ||
        !attributes(root, FILE_ATTRIBUTE_READONLY, changed, error)) return false;
    // Let Windows apply the already validated, app-owned customization.
    // Long paths retain the filesystem-based implementation.
    if (root.length() < MAX_PATH && iconPath.length() < MAX_PATH) {
        if (!applyNativeIcon(root, iconPath, changed, error))
            return false;
    }

    QByteArray actualIni;
    bool actualExists;
    if (!read(iniPath, &actualIni, &actualExists, error) || !actualExists)
        return fail(error, "Cannot verify applied library icon metadata.");

    settings.setValue(key + "iniBytes", actualIni);
    settings.setValue(key + "iconPath", iconPath);
    settings.remove(key + "libraryPending");
    settings.remove(key + "libraryInstalledPending");
    settings.sync();
    // Retain libraryIconBytes and legacy recovery evidence, but never use them
    // as deletion authority. The portable implementation could adopt an
    // identical user icon; it stored neither creation provenance nor file ID.
    // Legacy sea.ico cleanup is manual: local deletion could sync to the server.
    return settings.status() == QSettings::NoError || fail(error, "Could not finalize icon recovery settings; retry the update.");
}
}
#endif
