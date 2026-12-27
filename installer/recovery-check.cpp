// Run only after both client processes have exited. No client initialization,
// no network, no SQL writes. Missing/inaccessible configured data fails closed.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>
namespace fs = std::filesystem;
enum Outcome { Clear = 0, Pending = 10, Unknown = 11 };
static void require(bool valid) { if (!valid) throw Unknown; }
static std::wstring env(const wchar_t *key) {
    const wchar_t *value = _wgetenv(key);
    return value ? value : L"";
}
static fs::path local(fs::path p) {
    p.make_preferred();
    require(p.is_absolute() && p.root_name().native().size() == 2 &&
            GetDriveTypeW(p.root_path().c_str()) == DRIVE_FIXED);
    fs::path cur = p.root_path();
    for (auto &part : p.relative_path()) {
        require(part != L".." && part.native().find(L':') == std::wstring::npos);
        cur /= part;
        DWORD attrs = GetFileAttributesW(cur.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            DWORD err = GetLastError();
            require(err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND);
            break;
        }
        require(!(attrs & FILE_ATTRIBUTE_REPARSE_POINT));
    }
    return p;
}
static void inspect(const fs::path &folder, bool required) {
    auto file = local(folder / L"repo.db");
    if (!required && !fs::exists(file)) return;
    require(fs::is_regular_file(file) && fs::file_size(file)>0);
    for (auto ext : {L"-journal",L"-wal",L"-shm"}) {
        auto sidecar = local(file.native()+ext);
        require(!fs::exists(sidecar) || fs::file_size(sidecar)==0);
    }
    sqlite3 *raw = nullptr;
    auto rc = sqlite3_open_v2(file.u8string().c_str(), &raw, SQLITE_OPEN_READONLY, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    require(rc==SQLITE_OK && sqlite3_db_readonly(raw,"main")==1);
    auto query = [raw](const char *sql) {
        sqlite3_stmt *st = nullptr;
        require(sqlite3_prepare_v2(raw,sql,-1,&st,nullptr)==SQLITE_OK);
        std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> guard(st,sqlite3_finalize);
        require(sqlite3_step(st)==SQLITE_ROW && sqlite3_column_type(st,0)==SQLITE_INTEGER);
        int val=sqlite3_column_int(st,0);
        require(sqlite3_step(st)==SQLITE_DONE);
        return val;
    };
    require(query("SELECT count(*) FROM sqlite_master WHERE type='table' AND name='LockedFiles'")==1);
    if (query("SELECT EXISTS(SELECT 1 FROM LockedFiles)")) throw Pending;
}
static void profile(const fs::path &home, const fs::path &ccnet) {
    const auto cfg=local(ccnet/L"seafile.ini");
    if (fs::exists(cfg)) {
        require(fs::is_regular_file(cfg) && fs::file_size(cfg)<=32768);
        std::ifstream reader(cfg,std::ios::binary);
        std::string line;
        require(bool(std::getline(reader,line)) && line.find('\0')==std::string::npos);
        if (!line.empty() && line.back()=='\r') line.pop_back();
        if (line.compare(0,3,"\xef\xbb\xbf")==0) line.erase(0,3);
        inspect(fs::u8path(line),true);
    }
    inspect(home/L"AppData/Local/Seafile/daemon-data",false);
}
static void allProfiles() {
    auto home=fs::path(env(L"USERPROFILE"));
    profile(home,home/L"ccnet");
    if (!env(L"CCNET_CONF_DIR").empty()) profile(home,env(L"CCNET_CONF_DIR"));
    if (!env(L"SEAFILE_DATA_DIR").empty()) inspect(env(L"SEAFILE_DATA_DIR"),true);
    if (!env(L"LOCALAPPDATA").empty()) inspect(fs::path(env(L"LOCALAPPDATA"))/L"Seafile/daemon-data",false);
    HKEY root;
    require(RegOpenKeyExW(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList",0,
        KEY_READ|KEY_WOW64_64KEY,&root)==ERROR_SUCCESS);
    for (DWORD i=0;;++i) {
        wchar_t sid[256]; DWORD size=256;
        LONG err=RegEnumKeyExW(root,i,sid,&size,nullptr,nullptr,nullptr,nullptr);
        if (err==ERROR_NO_MORE_ITEMS) break;
        require(err==ERROR_SUCCESS);
        if (wcsncmp(sid,L"S-1-5-21-",9) && wcsncmp(sid,L"S-1-12-1-",9)) continue;
        wchar_t name[32768]; size=sizeof(name);
        require(RegGetValueW(root,sid,L"ProfileImagePath",RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,
                             nullptr,name,&size)==ERROR_SUCCESS);
        const fs::path dir(name);
        profile(dir,dir/L"ccnet");
    }
    RegCloseKey(root);
}
int wmain(int argc, wchar_t **argv) {
    try {
        if (argc==2 && !wcscmp(argv[1],L"--stopped-profiles")) allProfiles();
        else if (argc==3 && !wcscmp(argv[1],L"--directory")) inspect(argv[2],true);
        else if (argc==3 && !wcscmp(argv[1],L"--home")) profile(argv[2],fs::path(argv[2])/L"ccnet");
        else return Unknown;
        return Clear;
    } catch (Outcome status) { return status; }
      catch (...) { return Unknown; }
}
