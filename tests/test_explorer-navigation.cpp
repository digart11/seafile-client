#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <iostream>
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>

#include "sync-paths.h"
#include "utils/explorer-navigation.h"

namespace {

bool check(bool passed, const char* description)
{
    if (!passed)
        qCritical().noquote() << description;
    return passed;
}

const QString kClsid = QStringLiteral("Software\\Classes\\CLSID\\");
const QString kExplorer = QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\");

bool keyExists(const QString& path)
{
    HKEY key;
    const LSTATUS result = RegOpenKeyExW(HKEY_CURRENT_USER,
        reinterpret_cast<LPCWSTR>(path.utf16()), 0, KEY_READ | KEY_WOW64_64KEY, &key);
    if (result == ERROR_SUCCESS)
        RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

bool registryString(const QString& path, const wchar_t* name, const QString& expected)
{
    wchar_t buffer[2048]{};
    DWORD size = sizeof(buffer);
    const LSTATUS result = RegGetValueW(HKEY_CURRENT_USER,
        reinterpret_cast<LPCWSTR>(path.utf16()), name,
        RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, buffer, &size);
    return result == ERROR_SUCCESS && QString::fromWCharArray(buffer) == expected;
}

bool registryDword(const QString& path, const wchar_t* name, DWORD expected)
{
    DWORD value = 0;
    DWORD size = sizeof(value);
    const LSTATUS result = RegGetValueW(HKEY_CURRENT_USER,
        reinterpret_cast<LPCWSTR>(path.utf16()), name,
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &value, &size);
    return result == ERROR_SUCCESS && value == expected;
}

bool shellShowsChild(const QString& parseName, const QString& expected)
{
    PIDLIST_ABSOLUTE pidl = nullptr;
    HRESULT hr = SHParseDisplayName(reinterpret_cast<LPCWSTR>(parseName.utf16()),
                                    nullptr, &pidl, 0, nullptr);
    if (FAILED(hr)) {
        qCritical() << "SHParseDisplayName failed" << Qt::hex << hr;
        return false;
    }
    IShellFolder* folder = nullptr;
    hr = SHBindToObject(nullptr, pidl, nullptr, IID_PPV_ARGS(&folder));
    CoTaskMemFree(pidl);
    if (FAILED(hr)) {
        qCritical() << "SHBindToObject failed" << Qt::hex << hr;
        return false;
    }

    IEnumIDList* children = nullptr;
    hr = folder->EnumObjects(nullptr, SHCONTF_FOLDERS, &children);
    bool found = false;
    if (hr == S_OK) {
        PITEMID_CHILD child = nullptr;
        while (children->Next(1, &child, nullptr) == S_OK) {
            STRRET name;
            wchar_t text[MAX_PATH]{};
            if (SUCCEEDED(folder->GetDisplayNameOf(child, SHGDN_INFOLDER, &name)) &&
                SUCCEEDED(StrRetToBufW(&name, child, text, MAX_PATH)) &&
                QString::fromWCharArray(text) == expected)
                found = true;
            CoTaskMemFree(child);
        }
        children->Release();
    }
    folder->Release();
    return found;
}

}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() == 3 && args.at(1) == "--unregister")
        return ExplorerNavigation::unregisterEntry(QUuid(args.at(2))) ? 0 : 1;
    if (args.size() < 2 || args.size() > 3 || (args.size() == 3 && args.at(2) != "--preview"))
        return 2;

    QTemporaryDir temp;
    if (!check(temp.isValid(), "Create disposable test directory"))
        return 1;
    const QDir parent(temp.path());
    const QString root = parent.filePath(QStringLiteral(u"Cloud %USERPROFILE% \u6E2C\u8A66"));
    const QString inside = QDir(root).filePath("Inside");
    const QString external = parent.filePath("External");
    const QString marker = parent.filePath("existing.txt");
    QFile existing(marker);
    if (!check(QDir().mkpath(inside) && QDir().mkpath(QDir(external).filePath("Retargeted")) &&
                   existing.open(QIODevice::WriteOnly | QIODevice::NewOnly),
               "Create test folders and an existing file"))
        return 1;
    existing.close();

    bool ok = true;
    ok &= check(SyncPaths::resolved("relative").isEmpty() &&
                    SyncPaths::same(SyncPaths::resolved(QDir(root).filePath("Inside/../New")),
                                    QDir(SyncPaths::resolved(root)).filePath("New")),
                "Normalize an absolute destination with a missing leaf");
    ok &= check(SyncPaths::contains(root.toUpper(), inside) &&
                    !SyncPaths::contains(root, root + "-another") &&
                    SyncPaths::overlaps(inside, root) && !SyncPaths::overlaps(root, external),
                "Compare Windows paths case-insensitively at folder boundaries");
    ok &= check(SyncPaths::occupied(marker) && !SyncPaths::occupied(QDir(root).filePath("Free")),
                "Detect an occupied destination");
    const QString alternative = QDir(root).filePath("Inside-1");
    ok &= check(SyncPaths::newWorktree(root, "Inside") == alternative &&
                QDir().mkdir(alternative) && !QDir().mkdir(alternative) &&
                SyncPaths::newWorktree(root, "Inside") == QDir(root).filePath("Inside-2") &&
                SyncPaths::newWorktree(root, "../escape").isEmpty(),
                "Preview an unused suffix and reject a competing directory creation");
    ok &= check(SyncPaths::validFolderName(QStringLiteral(u"Library \u6E2C\u8A66")) &&
                    !SyncPaths::validFolderName("..") && !SyncPaths::validFolderName("a/b") &&
                    !SyncPaths::validFolderName("a\\b") && !SyncPaths::validFolderName("NUL.txt") &&
                    !SyncPaths::validFolderName("Library.") && !SyncPaths::validFolderName("Library "),
                "Reject traversal and invalid Windows folder names");

    QProcess junction;
    junction.setWorkingDirectory(temp.path());
    junction.start("powershell.exe", {"-NoProfile", "-NonInteractive", "-Command",
        "New-Item -ItemType Junction -Path Alias -Target (Join-Path (Get-Location) External) -ErrorAction Stop"});
    const QString alias = parent.filePath("Alias");
    const bool linked = junction.waitForFinished(10000) && junction.exitStatus() == QProcess::NormalExit &&
        junction.exitCode() == 0;
    if (linked) {
        ok &= check(SyncPaths::same(SyncPaths::resolved(alias + "/New"), external + "/New"),
                    "Resolve a junction before comparing a not-yet-created worktree");
        ok &= check(QDir().rmdir(alias), "Remove the test junction without removing its target");
    } else {
        qInfo() << "Junction test skipped because Windows could not create a junction in the temporary directory.";
    }

    using namespace ExplorerNavigation;
    const QList<Library> libraries{{"inside", "Inside", inside}, {"outside", "Outside", external}};
    QString selected;
    const auto initial = plan(root, libraries, selected);
    ok &= check(selected == "inside" && initial.label == "Seafile" &&
                    SyncPaths::same(initial.target, SyncPaths::resolved(inside)),
                "Initialize the selection to an available library");
    selected = "outside";
    const auto externalEntry = plan(root, libraries, selected);
    const auto renamed = plan(root, {{"outside", "Renamed", QDir(external).filePath("Retargeted")}}, selected);
    ok &= check(initial.id == externalEntry.id && externalEntry.id == renamed.id &&
                    initial.label == externalEntry.label && externalEntry.label == renamed.label &&
                    SyncPaths::same(externalEntry.target, SyncPaths::resolved(external)) &&
                    SyncPaths::same(renamed.target, SyncPaths::resolved(QDir(external).filePath("Retargeted"))),
                "Retarget the same Seafile entry directly to the selected library worktree");
    const auto unavailable = plan(root, {libraries.first(), {"outside", "Outside", external, false}}, selected);
    ok &= check(selected == "outside" && unavailable.target.isEmpty(),
                "Preserve an unavailable selection even with another library present");
    selected.clear();
    const auto fallback = plan(root, {}, selected);
    ok &= check(selected.isEmpty() && fallback.id == initial.id &&
                    SyncPaths::same(fallback.target, SyncPaths::resolved(root)),
                "Use the configured folder until a library is available");
    if (!ok)
        return 1;

    const QUuid uuid = QUuid::createUuid();
    const QString id = uuid.toString().toUpper();
    const QString clsid = kClsid + id;
    const QString desktop = kExplorer + "Desktop\\NameSpace\\" + id;
    const QString hidden = kExplorer + "HideDesktopIcons\\NewStartPanel";
    const QString parseName = "::" + id;
    const QString title = initial.label + " (disposable test)";
    ok &= check(!keyExists(clsid) && !keyExists(desktop), "Start with a fresh CLSID");
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!check(SUCCEEDED(initialized), "Initialize Windows Shell COM"))
        return 1;

    ok &= check(registerEntry({uuid, title, root}, args.at(1)), "Register disposable navigation entry");
    ok &= check(registerEntry({uuid, title, root}, args.at(1)), "Register the same entry again");
    ok &= check(registryString(clsid, nullptr, title) && registryString(desktop, nullptr, title) &&
                registryString(clsid + "\\Instance\\InitPropertyBag", L"TargetFolderPath",
                               QDir::toNativeSeparators(root)) &&
                registryDword(clsid, L"System.IsPinnedToNameSpaceTree", 1) &&
                registryDword(clsid + "\\ShellFolder", L"Attributes", 0xF080004D) &&
                registryDword(hidden, reinterpret_cast<LPCWSTR>(id.utf16()), 1),
                "Verify native CLSID, namespace, target and desktop-hiding registry values");
    ok &= check(shellShowsChild(parseName, "Inside"), "Bind the registered object and enumerate its real child");
    ok &= check(registerEntry({uuid, title, external}, args.at(1)) &&
                    registryString(clsid + "\\Instance\\InitPropertyBag", L"TargetFolderPath",
                                   QDir::toNativeSeparators(external)),
                "Retarget the existing CLSID without publishing a new entry");
    if (ok && args.size() == 3) {
        qInfo().noquote() << "Disposable entry" << id << "opens" << QDir::toNativeSeparators(external);
        qInfo().noquote() << "Keep this process open while testing. Press Enter to unregister and remove the folder.";
        QProcess::startDetached("explorer.exe", QStringList{"shell:" + parseName});
        std::cin.get();
    }
    ok &= check(unregisterEntry(uuid) && unregisterEntry(uuid), "Unregister twice");
    ok &= check(!keyExists(clsid) && !keyExists(desktop) &&
                    !registryDword(hidden, reinterpret_cast<LPCWSTR>(id.utf16()), 1) &&
                    QFileInfo(inside).isDir() && QFileInfo(marker).isFile(),
                "Remove only the registration and preserve the disposable files");
    CoUninitialize();
    if (ok)
        qInfo() << "Explorer registration and sync path tests passed.";
    return ok ? 0 : 1;
}
