// Standalone QtCore/Win32 tests. All filesystem changes are confined to TEMP.
#include "../src/ui/library-root-icon.h"
#include <objbase.h>
#include <shlobj.h>
#include <iostream>
#include <stdexcept>
#include <functional>

namespace {
void check(bool value, const char *message) { if (!value) throw std::runtime_error(message); }
struct Fixture {
    QTemporaryDir temporary;
    QString root, ini, icon, lock;
    QSettings settings;
    QByteArray bundled;
    const QString key = "CloudFolder/icons/test/";
    bool changed = false;
    QString error;
    Fixture(const QByteArray& bytes, const QString& name = "Library")
        : settings(temporary.path() + "/ownership.ini", QSettings::IniFormat), bundled(bytes)
    {
        check(temporary.isValid(), "temporary directory");
        root = QDir::toNativeSeparators(temporary.path() + "/" + name);
        check(QDir().mkpath(root), "create test root");
        ini = root + "\\desktop.ini"; icon = root + "\\sea.ico";
        lock = temporary.path() + "/transaction.lock";
        put(LibraryRootIcon::installedIconPath(), bundled);
    }
    ~Fixture() {
        SetFileAttributesW(reinterpret_cast<LPCWSTR>(ini.utf16()), FILE_ATTRIBUTE_NORMAL);
        SetFileAttributesW(reinterpret_cast<LPCWSTR>(icon.utf16()), FILE_ATTRIBUTE_NORMAL);
        SetFileAttributesW(reinterpret_cast<LPCWSTR>(root.utf16()), FILE_ATTRIBUTE_NORMAL);
    }
    QByteArray get(const QString& path) {
        QFile file(path); check(file.open(QIODevice::ReadOnly), "read fixture file"); return file.readAll();
    }
    void put(const QString& path, const QByteArray& bytes) {
        SetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()), FILE_ATTRIBUTE_NORMAL);
        QFile file(path); check(file.open(QIODevice::WriteOnly), "write fixture file");
        check(file.write(bytes) == bytes.size(), "complete fixture write");
    }
    bool apply() {
        error.clear();
        const bool ok = LibraryRootIcon::apply(root, settings, key, lock, &changed, &error);
        if (!ok && qEnvironmentVariableIsSet("SEAFILE_ICON_TEST_VERBOSE"))
            std::cerr << error.toStdString() << '\n';
        return ok;
    }
    QByteArray desired(const QByteArray& old = {}) {
        return LibraryRootIcon::iconIni(old, LibraryRootIcon::installedIconPath());
    }
    QByteArray legacy(bool relative = true) {
        const QByteArray bytes = LibraryRootIcon::encode(
            "; Seafile library root icon v1\r\n[.ShellClassInfo]\r\n" +
            (relative ? QString("IconFile=.\\sea.ico\r\nIconIndex=0\r\n") :
                        QString("IconResource=C:\\Former installation\\cached.ico,0\r\n")) +
            "InfoTip=Keep this customization\r\n[ViewState]\r\nMode=4\r\n");
        put(ini, bytes);
        settings.setValue(key + "iniBytes", bytes);
        settings.setValue(key + "iconPath", relative ? icon : QString("C:/Former installation/cached.ico"));
        if (relative) {
            put(icon, bundled);
            settings.setValue(key + "libraryIconBytes", bundled);
        }
        settings.sync();
        return bytes;
    }
    void portableJournal(const QByteArray& old = {}) {
        const QByteArray next = LibraryRootIcon::encode(
            "; Seafile library root icon v1\r\n[.ShellClassInfo]\r\nIconFile=.\\sea.ico\r\nIconIndex=0\r\n");
        QVariantMap pending{{"oldIni", old}, {"hadIni", !old.isEmpty()}, {"newIni", next},
                            {"oldIcon", QByteArray()}, {"hadIcon", false}, {"newIcon", bundled}};
        settings.setValue(key + "libraryPending", pending); settings.sync();
    }
    void installedJournal(const QByteArray& old = {}) {
        settings.setValue(key + "libraryInstalledPending",
            QVariantMap{{"oldIni", old}, {"hadIni", !old.isEmpty()}, {"newIni", desired(old)}});
        settings.sync();
    }
    void shell() {
        SHChangeNotify(SHCNE_UPDATEITEM | SHCNE_ATTRIBUTES, SHCNF_PATHW,
                       reinterpret_cast<LPCWSTR>(root.utf16()), nullptr);
        SHFILEINFOW info{};
        check(SHGetFileInfoW(reinterpret_cast<LPCWSTR>(root.utf16()), 0, &info, sizeof(info), SHGFI_ICONLOCATION) != 0,
              "Shell resolves folder icon");
        check(QFileInfo(QString::fromWCharArray(info.szDisplayName)).canonicalFilePath().compare(
              QFileInfo(LibraryRootIcon::installedIconPath()).canonicalFilePath(), Qt::CaseInsensitive) == 0 && info.iIcon == 0,
              "Shell resolves installed icon beside test executable");
    }
};
}

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    // Never allow this test's installed-icon fixtures to touch an installation.
    const QString appDir = QFileInfo(QCoreApplication::applicationDirPath()).canonicalFilePath();
    const QString temp = QFileInfo(QDir::tempPath()).canonicalFilePath() + "/";
    if (!appDir.startsWith(temp, Qt::CaseInsensitive) ||
        !QFileInfo(appDir).fileName().startsWith("seafile-icon-tests-") || argc != 2) return 2;
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) return 2;
    QFile resource(QString::fromLocal8Bit(argv[1]));
    if (!resource.open(QIODevice::ReadOnly)) return 2;
    const QByteArray bundled = resource.readAll();
    int failures = 0, passed = 0;
    auto test = [&](const char *name, const std::function<void()>& body) {
        try { body(); ++passed; std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& e) { ++failures; std::cerr << "FAIL " << name << ": " << e.what() << '\n'; }
    };
    test("New root receives only desktop.ini referencing applicationDirPath", [&] {
        Fixture f(bundled); check(f.apply() && f.changed, "install INI");
        check(f.get(f.ini) == f.desired(), "exact installed icon format");
        check(!QFileInfo::exists(f.icon) && QDir(f.root).entryList(QDir::Files | QDir::Hidden | QDir::System).size() == 1,
              "only desktop.ini created");
        check(QFileInfo(LibraryRootIcon::installedIconPath()).absolutePath() == QCoreApplication::applicationDirPath(),
              "dynamic application directory"); f.shell();
    });
    test("Hidden/System INI and folder ReadOnly attributes, preserving other bits", [&] {
        Fixture f(bundled);
        check(SetFileAttributesW(reinterpret_cast<LPCWSTR>(f.root.utf16()), FILE_ATTRIBUTE_SYSTEM), "fixture folder attributes");
        check(f.apply(), "install");
        DWORD ini = GetFileAttributesW(reinterpret_cast<LPCWSTR>(f.ini.utf16()));
        DWORD root = GetFileAttributesW(reinterpret_cast<LPCWSTR>(f.root.utf16()));
        check((ini & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) == (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM),
              "Hidden and System");
        check((root & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM)) == (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM),
              "ReadOnly and preserved System");
        check(SetFileAttributesW(reinterpret_cast<LPCWSTR>(f.ini.utf16()), FILE_ATTRIBUTE_NORMAL), "reset INI attributes");
        check(f.apply() && f.changed, "repair attributes");
        f.shell();
    });
    test("Relative migration preserves legacy icon and unrelated INI settings", [&] {
        Fixture f(bundled); auto old = f.legacy(); auto time = QFileInfo(f.icon).lastModified();
        DWORD attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(f.icon.utf16()));
        check(f.apply() && f.get(f.ini) == f.desired(old), "migrate relative reference");
        check(f.get(f.icon) == bundled && QFileInfo(f.icon).lastModified() == time &&
              GetFileAttributesW(reinterpret_cast<LPCWSTR>(f.icon.utf16())) == attrs, "manual cleanup only"); f.shell();
    });
    test("Cached absolute migration preserves unrelated INI settings", [&] {
        Fixture f(bundled); auto old = f.legacy(false);
        check(f.apply() && f.get(f.ini) == f.desired(old) && !QFileInfo::exists(f.icon), "migrate cached path"); f.shell();
    });
    test("Unrelated desktop.ini and matching icon are not ownership", [&] {
        Fixture f(bundled); auto old = f.legacy(); f.settings.clear(); f.settings.sync();
        check(!f.apply() && f.get(f.ini) == old && f.get(f.icon) == bundled, "unowned files preserved");
    });
    test("Unrelated sea.ico is never changed or deleted", [&] {
        Fixture f(bundled); f.put(f.icon, "user icon");
        check(f.apply() && f.get(f.icon) == "user icon", "user icon untouched"); f.shell();
    });
    test("Adopted identical user icon cannot be distinguished by old byte metadata", [&] {
        Fixture f(bundled); f.legacy();
        check(f.apply() && f.get(f.icon) == bundled && f.settings.contains(f.key + "libraryIconBytes"), "ambiguous ownership retained");
    });
    test("Second execution with reopened settings changes no files or timestamps", [&] {
        Fixture f(bundled); check(f.apply(), "install");
        const QStringList paths{f.ini, LibraryRootIcon::installedIconPath(), f.settings.fileName()};
        QList<QByteArray> contents; QList<QDateTime> modified;
        for (const auto& path : paths) { contents << f.get(path); modified << QFileInfo(path).lastModified(); }
        QSettings reopened(f.settings.fileName(), QSettings::IniFormat);
        bool changed = true; QString error;
        check(LibraryRootIcon::apply(f.root, reopened, f.key, f.lock, &changed, &error) && !changed, "idempotent apply");
        for (int i = 0; i < paths.size(); ++i)
            check(contents[i] == f.get(paths[i]) && modified[i] == QFileInfo(paths[i]).lastModified(), "unchanged file");
        check(!QFileInfo::exists(f.icon), "no local icon");
    });
    test("Missing installed icon preserves working relative configuration", [&] {
        Fixture f(bundled); auto old = f.legacy(); check(QFile::remove(LibraryRootIcon::installedIconPath()), "remove fixture installed icon");
        check(!f.apply() && f.get(f.ini) == old && f.get(f.icon) == bundled, "working configuration retained");
    });
    test("Corrupt installed image payload preserves working relative configuration", [&] {
        Fixture f(bundled); auto old = f.legacy();
        QByteArray damaged = bundled; int table = 6 + (quint8(bundled[4]) | (quint8(bundled[5]) << 8)) * 16;
        for (qsizetype i = table; i < damaged.size(); ++i) damaged[i] = '\0';
        f.put(LibraryRootIcon::installedIconPath(), damaged);
        check(!f.apply() && f.get(f.ini) == old && f.get(f.icon) == bundled, "bad installed asset rejected");
    });
    test("Missing legacy icon is never recreated", [&] {
        Fixture f(bundled); f.legacy(); check(QFile::remove(f.icon), "remove fixture legacy icon");
        check(f.apply() && !QFileInfo::exists(f.icon), "only INI migrated"); f.shell();
    });
    test("Corrupt or replaced legacy icon remains untouched during migration", [&] {
        Fixture f(bundled); f.legacy(); f.put(f.icon, "replacement");
        check(f.apply() && f.get(f.icon) == "replacement", "unrelated legacy replacement retained");
    });
    test("No recursive subfolder changes", [&] {
        Fixture f(bundled); QString child = f.root + "/User"; check(QDir().mkpath(child), "child directory");
        f.put(child + "/desktop.ini", "user INI"); f.put(child + "/sea.ico", "user icon");
        check(f.apply() && f.get(child + "/desktop.ini") == "user INI" && f.get(child + "/sea.ico") == "user icon",
              "child files preserved");
    });
    test("Managed INI modified externally is preserved", [&] {
        Fixture f(bundled); auto edited = f.legacy() + QByteArray("external change"); f.put(f.ini, edited);
        check(!f.apply() && f.get(f.ini) == edited, "modified INI rejected");
    });
    test("Unfinished portable transaction before icon publication makes no icon copy", [&] {
        Fixture f(bundled); f.portableJournal();
        check(f.apply() && !QFileInfo::exists(f.icon) && !f.settings.contains(f.key + "libraryPending"), "supersede portable journal"); f.shell();
    });
    test("Unfinished portable transaction after icon publication preserves icon", [&] {
        Fixture f(bundled); f.portableJournal(); f.put(f.icon, bundled);
        check(f.apply() && f.get(f.icon) == bundled, "preserve manually cleaned legacy file"); f.shell();
    });
    test("Unfinished portable transaction after INI publication migrates safely", [&] {
        Fixture f(bundled); f.portableJournal();
        auto next = f.settings.value(f.key + "libraryPending").toMap().value("newIni").toByteArray();
        f.put(f.ini, next); f.put(f.icon, bundled);
        check(f.apply() && f.get(f.ini) == f.desired(next) && f.get(f.icon) == bundled, "migrate interrupted portable INI"); f.shell();
    });
    test("Installed transaction resumes after INI publication and repairs attributes", [&] {
        Fixture f(bundled); auto old = f.legacy(); f.installedJournal(old); f.put(f.ini, f.desired(old));
        check(f.apply() && !f.settings.contains(f.key + "libraryInstalledPending"), "finish installed journal"); f.shell();
    });
    test("Locked INI preserves working configuration then recovers", [&] {
        Fixture f(bundled); auto old = f.legacy();
        HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(f.ini.utf16()), GENERIC_READ, FILE_SHARE_READ,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        check(handle != INVALID_HANDLE_VALUE, "lock fixture");
        bool result = f.apply(); CloseHandle(handle);
        check(!result && f.get(f.ini) == old && f.get(f.icon) == bundled &&
              f.settings.contains(f.key + "libraryInstalledPending"), "working state retained");
        check(f.apply(), "retry"); f.shell();
    });
    test("Recovery refuses external edits", [&] {
        Fixture f(bundled); f.installedJournal(); f.put(f.ini, "third party");
        check(!f.apply() && f.get(f.ini) == "third party" && !QFileInfo::exists(f.icon), "preserve third party");
    });
    test("Previously synchronized owned relative INI is recognized on replay", [&] {
        Fixture f(bundled); auto old = f.legacy(); check(f.apply(), "migrate"); f.put(f.ini, old);
        check(f.apply() && f.get(f.ini) == f.desired(old), "replayed snapshot migrated");
    });
    test("Moved installation reference is updated dynamically", [&] {
        Fixture f(bundled); auto old = LibraryRootIcon::iconIni({}, "C:\\Old installation\\sea.ico");
        f.put(f.ini, old); f.settings.setValue(f.key + "iniBytes", old); f.settings.sync();
        check(f.apply() && f.get(f.ini) == f.desired(old), "current executable directory used"); f.shell();
    });
    test("Different library paths share one installed icon", [&] {
        Fixture a(bundled, "Library with spaces"), b(bundled, QString::fromUtf8("Nested/\xe6\xb5\x8b\xe8\xaf\x95"));
        check(a.apply() && b.apply() && a.get(a.ini) == b.get(b.ini) &&
              !QFileInfo::exists(a.icon) && !QFileInfo::exists(b.icon), "single installed asset"); a.shell(); b.shell();
    });
    test("Competing transaction makes no changes", [&] {
        Fixture f(bundled); QLockFile lock(f.lock); check(lock.tryLock(0), "fixture lock");
        check(!f.apply() && !QFileInfo::exists(f.ini) && !QFileInfo::exists(f.icon), "serialize transaction");
    });
    std::cout << passed << " passed, " << failures << " failed\n";
    CoUninitialize();
    return failures ? 1 : 0;
}

