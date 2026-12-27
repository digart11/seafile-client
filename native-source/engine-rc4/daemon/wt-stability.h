/* Optional Windows scheduling hint for an already quiet, exact watcher path.
 * The normal indexer remains authoritative. Never hold watcher/queue locks here. */
#ifndef SEAF_WT_STABILITY_H
#define SEAF_WT_STABILITY_H

#include <windows.h>
#include <glib.h>
#include <wchar.h>

typedef struct {
    DWORD volume, index_hi, index_lo, bytes;
    FILETIME created, written;
    gboolean valid, busy;
} WtStableSample;

static gboolean
wt_stable_writer_blocked (const WtStableSample *sample)
{
    return sample && !sample->valid && sample->busy;
}

static gboolean
wt_stable_equal (const WtStableSample *a, const WtStableSample *b)
{
    return a && b && a->valid && b->valid &&
        a->volume == b->volume && a->index_hi == b->index_hi &&
        a->index_lo == b->index_lo && a->bytes == b->bytes &&
        CompareFileTime (&a->created, &b->created) == 0 &&
        CompareFileTime (&a->written, &b->written) == 0;
}

static gboolean
wt_stable_scratch_name (const WCHAR *name)
{
    static const WCHAR *const suffixes[] = {
        L"~", L".tmp", L".temp", L".part", L".partial", L".crdownload",
        L".download", L".filepart", L".swp", L".swo", L".sbak", L".bak", L".lock"
    };
    size_t n = wcslen (name);
    if (wcschr (L".~#", *name) || _wcsicmp (name, L"Thumbs.db") == 0 ||
        _wcsicmp (name, L"desktop.ini") == 0)
        return TRUE;
    for (size_t i = 0; i < G_N_ELEMENTS(suffixes); ++i) {
        size_t len = wcslen (suffixes[i]);
        if (n >= len && !_wcsicmp (name + n - len, suffixes[i]))
            return TRUE;
    }
    return FALSE;
}

/* Opt in only to direct local drive letters, never mapped/UNC, SUBST or device
 * namespaces. Check each directory separately before descending into it. */
static gboolean
wt_stable_local_path (const char *worktree, const char *relative, WCHAR *path, int capacity)
{
    WCHAR drive[4] = {0}, target[256];
    const WCHAR local[] = L"\\Device\\HarddiskVolume";
    int depth = 0;
    if (!worktree || !relative || !*relative)
        return FALSE;
    wmemcpy (path, L"\\\\?\\", 4);
    int n = MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, worktree, -1,
                                 path + 4, capacity - 5);
    if (n < 4 || !((path[4] >= L'A' && path[4] <= L'Z') ||
                   (path[4] >= L'a' && path[4] <= L'z')) ||
        path[5] != L':' || (path[6] != L'\\' && path[6] != L'/'))
        return FALSE;
    int start = 4 + n - 1;
    if (path[start-1] != L'\\' && path[start-1] != L'/')
        path[start++] = L'\\';
    if (!MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, relative, -1,
                              path + start, capacity - start))
        return FALSE;
    drive[0] = path[4];
    drive[1] = L':';
    if (!QueryDosDeviceW (drive, target, G_N_ELEMENTS(target)) ||
        wcsncmp (target, local, G_N_ELEMENTS(local)-1) != 0)
        return FALSE;
    const WCHAR *number = target + G_N_ELEMENTS(local)-1;
    if (!*number || number[wcsspn (number, L"0123456789")])
        return FALSE;
    drive[2] = path[6] = L'\\';
    if (GetDriveTypeW (drive) != DRIVE_FIXED)
        return FALSE;

    WCHAR *part = path + 7;
    for (WCHAR *p = part; ; ++p) {
        if (*p && *p != L'/' && *p != L'\\') {
            if (*p < 32 || wcschr (L":*?\"<>|", *p))
                return FALSE;
            continue;
        }
        if (p == part || p[-1] == L'.' || p[-1] == L' ' || ++depth > 32)
            return FALSE;
        gboolean leaf = !*p;
        *p = 0;
        if (part >= path + start && wt_stable_scratch_name (part))
            return FALSE;
        if (leaf)
            return TRUE;
        DWORD attr = GetFileAttributesW (path);
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) ||
            (attr & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE |
                     FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)))
            return FALSE;
        *p = L'\\';
        part = p + 1;
    }
}

static gboolean
wt_stable_regular (DWORD attrs, DWORD hi, DWORD lo)
{
    DWORD reject = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT |
        FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_TEMPORARY | FILE_ATTRIBUTE_DEVICE |
        FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS |
        FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_HIDDEN;
    return !(attrs & reject) && hi == 0 && lo <= 1024 * 1024;
}

/* One bounded metadata probe, no sleep or payload read. Only an explicit
 * sharing violation for an eligible path is a busy signal. The OS cannot
 * distinguish a writer from a deleter or another handle denying read access. */
static gboolean
wt_stable_sample (const char *worktree, const char *relative, WtStableSample *out)
{
    WCHAR path[1024];
    WIN32_FILE_ATTRIBUTE_DATA attr;
    BY_HANDLE_FILE_INFORMATION info;
    if (!out)
        return FALSE;
    ZeroMemory (out, sizeof *out);
    if (!wt_stable_local_path (worktree, relative, path, G_N_ELEMENTS(path)) ||
        !GetFileAttributesExW (path, GetFileExInfoStandard, &attr) ||
        !wt_stable_regular (attr.dwFileAttributes, attr.nFileSizeHigh, attr.nFileSizeLow))
        return FALSE;

    HANDLE file = CreateFileW (path, FILE_READ_DATA | FILE_READ_ATTRIBUTES,
                               FILE_SHARE_READ, NULL, OPEN_EXISTING,
                               FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        out->busy = GetLastError () == ERROR_SHARING_VIOLATION;
        return FALSE;
    }
    gboolean ok = GetFileType (file) == FILE_TYPE_DISK &&
        GetFileInformationByHandle (file, &info);
    CloseHandle (file);
    if (!ok || !wt_stable_regular (info.dwFileAttributes, info.nFileSizeHigh, info.nFileSizeLow) ||
        info.nNumberOfLinks != 1 || !info.dwVolumeSerialNumber ||
        !(info.nFileIndexHigh || info.nFileIndexLow) ||
        !info.nFileSizeLow || info.nFileSizeLow != attr.nFileSizeLow ||
        CompareFileTime (&attr.ftLastWriteTime, &info.ftLastWriteTime) != 0 ||
        CompareFileTime (&attr.ftCreationTime, &info.ftCreationTime) != 0)
        return FALSE;

    out->volume = info.dwVolumeSerialNumber;
    out->index_hi = info.nFileIndexHigh;
    out->index_lo = info.nFileIndexLow;
    out->bytes = info.nFileSizeLow;
    out->created = info.ftCreationTime;
    out->written = info.ftLastWriteTime;
    out->valid = TRUE;
    return TRUE;
}

#endif /* SEAF_WT_STABILITY_H */
