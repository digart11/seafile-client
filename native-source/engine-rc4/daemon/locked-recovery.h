/* Only used by the Windows deferred checkout worker and the corresponding
 * RPCs. The source of truth remains LockedFiles. Authorizations are never
 * persisted or carried across a new pending revision. */
#ifndef SEAF_LOCKED_RECOVERY_H
#define SEAF_LOCKED_RECOVERY_H

typedef struct {
    gchar *confirmation; /* NULL after a blocked attempt */
    gint64 expires;
} PendingReview;

static void
pending_review_free (gpointer data)
{
    PendingReview *review = data;
    g_free (review->confirmation);
    g_free (review);
}

static void
review_set (SeafSyncManager *mgr, const char *id, const char *path,
            const char *confirmation)
{
    SeafSyncManagerPriv *priv = mgr->priv;
    char *key = g_strconcat (id, ":", path, NULL);
    PendingReview *entry = g_new0 (PendingReview, 1);
    entry->confirmation = g_strdup (confirmation);
    entry->expires = g_get_monotonic_time () + 120 * G_USEC_PER_SEC;
    pthread_mutex_lock (&priv->review_lock);
    /* Do not erase a user request submitted during the failed attempt. */
    if (!confirmation && g_hash_table_contains (priv->reviews, key)) {
        pending_review_free (entry);
        g_free (key);
    } else {
        g_hash_table_replace (priv->reviews, key, entry);
    }
    pthread_mutex_unlock (&priv->review_lock);
}

void
seaf_sync_manager_clear_pending_review (SeafSyncManager *mgr, const char *id,
                                        const char *path)
{
    if (!mgr || !id)
        return;
    SeafSyncManagerPriv *priv = mgr->priv;
    pthread_mutex_lock (&priv->review_lock);
    if (path) {
        char *key = g_strconcat (id, ":", path, NULL);
        g_hash_table_remove (priv->reviews, key);
        g_free (key);
    } else {
        GHashTableIter it;
        gpointer key;
        g_hash_table_iter_init (&it, priv->reviews);
        while (g_hash_table_iter_next (&it, &key, NULL))
            if (g_str_has_prefix (key, id))
                g_hash_table_iter_remove (&it);
    }
    pthread_mutex_unlock (&priv->review_lock);
}

/* No lock nesting with repo-mgr or filesystem operations. Parked rows do
 * not generate hashes, polls, history entries or HTTP traffic on retries. */
static gboolean
review_ready (SeafSyncManager *mgr, const char *id, const char *path, gchar **approval)
{
    char *key = g_strconcat (id, ":", path, NULL);
    SeafSyncManagerPriv *priv = mgr->priv;
    pthread_mutex_lock (&priv->review_lock);
    PendingReview *entry = g_hash_table_lookup (priv->reviews, key);
    gboolean ready = !entry;
    if (entry && entry->confirmation) {
        if (entry->expires > g_get_monotonic_time ()) {
            *approval = entry->confirmation;
            ready = TRUE;
        } else
            g_free (entry->confirmation);
        entry->confirmation = NULL;
    }
    pthread_mutex_unlock (&priv->review_lock);
    g_free (key);
    return ready;
}

static gboolean
pending_work_due (SeafSyncManager *mgr, SeafRepo *repo, gint64 now)
{
    guint count = seaf_repo_manager_pending_count (mgr->seaf->repo_mgr, repo->id);
    if (!count)
        return FALSE;
    SeafSyncManagerPriv *priv = mgr->priv;
    guint parked = 0;
    gboolean approved = FALSE;
    pthread_mutex_lock (&priv->review_lock);
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init (&iter, priv->reviews);
    while (g_hash_table_iter_next (&iter, &key, &value)) {
        if (!g_str_has_prefix (key, repo->id))
            continue;
        PendingReview *entry = value;
        if (entry->confirmation && entry->expires > g_get_monotonic_time ())
            approved = TRUE;
        else
            ++parked;
    }
    pthread_mutex_unlock (&priv->review_lock);
    /* Keep the regular cadence for open applications. A reviewed update
     * may run on the next tick, without changing scheduling of other repos. */
    return approved || (count > parked &&
                        (repo->last_check_locked_time == 0 ||
                         now - repo->last_check_locked_time >= CHECK_LOCKED_FILES_INTERVAL));
}

static gboolean
review_path_valid (const char *path)
{
    if (!path || !*path || !g_utf8_validate (path, -1, NULL) ||
        strpbrk (path, "\\:<>\"|?*\r\n"))
        return FALSE;
    const char *part = path;
    while (part) {
        const char *end = strchr (part, '/');
        size_t len = end ? (size_t)(end - part) : strlen (part);
        if (!len || part[len-1] == '.' || part[len-1] == ' ')
            return FALSE;
        part = end ? end + 1 : NULL;
    }
    return TRUE;
}

gboolean
seaf_sync_manager_pending_blocked (SeafSyncManager *mgr, const char *id, const char *path)
{
    if (!mgr || !is_uuid_valid (id) || !review_path_valid (path))
        return TRUE;
    char *key = g_strconcat (id, ":", path, NULL);
    pthread_mutex_lock (&mgr->priv->review_lock);
    gboolean found = g_hash_table_contains (mgr->priv->reviews, key);
    pthread_mutex_unlock (&mgr->priv->review_lock);
    g_free (key);
    if (found)
        return TRUE;
    g_rec_mutex_lock (&mgr->wake_admission);
    SeafRepo *repo = seaf_repo_manager_get_repo (mgr->seaf->repo_mgr, id);
    char *backup = repo && repo->worktree ?
        g_strconcat (repo->worktree, "/", path, ".sbak", NULL) : NULL;
    g_rec_mutex_unlock (&mgr->wake_admission);
    SeafStat st;
    gboolean blocked = !backup || seaf_stat (backup, &st) == 0 || errno != ENOENT;
    g_free (backup);
    return blocked;
}

gchar *
seaf_sync_manager_recovery_dir (SeafSyncManager *mgr, const char *id)
{
    if (!mgr || !is_uuid_valid (id))
        return NULL;
    return g_build_filename (mgr->seaf->seaf_dir, "recovery", id, NULL);
}

static gboolean
valid_local_digest (const char *text)
{
    return !strcmp (text, "-") ||
        (strlen (text) == 64 && strspn (text, "0123456789abcdef") == 64);
}

int
seaf_sync_manager_resolve_pending (SeafSyncManager *mgr, const char *id,
                                   const char *path, const char *confirmation)
{
    if (!mgr || !is_uuid_valid (id) || !review_path_valid (path) ||
        !confirmation || strlen (confirmation) > 170)
        return -1;
    char **parts = g_strsplit (confirmation, ":", 4);
    int result = -1;
    if (g_strv_length (parts) != 3 || strlen (parts[0]) != 40 ||
        !valid_local_digest (parts[1]) || !valid_local_digest (parts[2]))
        goto done;
    g_rec_mutex_lock (&mgr->wake_admission);
    SeafRepo *repo = seaf_repo_manager_get_repo (mgr->seaf->repo_mgr, id);
    if (repo && repo->worktree && repo->auto_sync && mgr->priv->auto_sync_enabled &&
        repo->token && !repo->worktree_invalid && !repo->delete_pending) {
        LockedFileSet *rows = seaf_repo_manager_get_locked_file_set (mgr->seaf->repo_mgr, id);
        LockedFile *row = locked_file_set_lookup (rows, path);
        if (row && !strcmp (row->operation, LOCKED_OP_UPDATE) &&
            !strcmp (row->file_id, parts[0])) {
            review_set (mgr, id, path, confirmation);
            result = 0;
        }
        locked_file_set_free (rows);
    }
    g_rec_mutex_unlock (&mgr->wake_admission);
done:
    g_strfreev (parts);
    return result;
}

/* Keep every parent pinned until all writes and handle-based renames
 * finish. Decline redirected paths, ambiguous streams, or linked files.
 * The recovery directory is local to the daemon, never a worktree. */
static gboolean
pin_directories (GPtrArray *pins, const char *dir, gboolean create, gboolean unique)
{
    gchar *root = g_strdelimit (g_strdup (dir), "\\", '/');
    gboolean ok = FALSE;
    char *first;
    if (!create && g_str_has_prefix (root, "//")) {
        /* Remote worktrees are supported, private storage stays local. */
        char *share = strchr (root + 2, '/');
        if (!share || !review_path_valid (root + 2))
            goto done;
        first = share + 1;
    } else {
        if (!g_ascii_isalpha (root[0]) || root[1] != ':' || root[2] != '/')
            goto done;
        wchar_t drive[] = { (wchar_t)root[0], L':', L'\\', 0 };
        if (create && GetDriveTypeW (drive) != DRIVE_FIXED)
            goto done;
        first = root + 3;
        if (*first && !review_path_valid (first))
            goto done;
    }
    for (char *component = first; *component; ) {
        char *sep = strchr (component, '/');
        if (sep)
            *sep = 0;
        wchar_t *wide = win32_long_path (root);
        if (!wide)
            goto done;
        if (create && ((!sep && unique) || GetFileAttributesW (wide) == INVALID_FILE_ATTRIBUTES) &&
            !CreateDirectoryW (wide, NULL) &&
            (GetLastError () != ERROR_ALREADY_EXISTS || (!sep && unique))) {
            g_free (wide);
            goto done;
        }
        HANDLE h = CreateFileW (wide, FILE_READ_ATTRIBUTES,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        g_free (wide);
        if (h == INVALID_HANDLE_VALUE)
            goto done;
        g_ptr_array_add (pins, h);
        BY_HANDLE_FILE_INFORMATION attr;
        if (!GetFileInformationByHandle (h, &attr) ||
            !(attr.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attr.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            goto done;
        if (!sep)
            break;
        *sep = '/';
        component = sep + 1;
    }
    ok = TRUE;
done:
    g_free (root);
    return ok;
}

static void
release_pins (GPtrArray *pins)
{
    for (guint i = pins->len; i > 0; --i)
        CloseHandle (g_ptr_array_index (pins, i - 1));
    g_ptr_array_free (pins, TRUE);
}

/* Validate before the original checkout probes a path for locks. Keep
 * parent directory handles through the entire recovery and row commit. */
static gboolean
guard_deferred_path (GPtrArray *pins, const char *worktree, const char *path)
{
    if (!review_path_valid (path))
        return FALSE;
    char *full = g_build_filename (worktree, path, NULL);
    char *dir = g_path_get_dirname (full);
    gboolean ok = pin_directories (pins, dir, FALSE, FALSE);
    const char *suffixes[] = { "", ".sbak", SEAF_TMP_EXT };
    for (guint i = 0; ok && i < G_N_ELEMENTS (suffixes); ++i) {
        char *name = g_strconcat (full, suffixes[i], NULL);
        wchar_t *wide = win32_long_path (name);
        DWORD attrs = wide ? GetFileAttributesW (wide) : INVALID_FILE_ATTRIBUTES;
        ok = wide && (attrs == INVALID_FILE_ATTRIBUTES ?
                      GetLastError () == ERROR_FILE_NOT_FOUND :
                      !(attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)));
        g_free (wide);
        g_free (name);
    }
    g_free (dir);
    g_free (full);
    return ok;
}

static gboolean
recovery_outside_libraries (const char *dir)
{
    gboolean ok = TRUE;
    char *candidate = g_utf8_casefold (dir, -1);
    g_strdelimit (candidate, "\\", '/');
    g_rec_mutex_lock (&seaf->sync_mgr->wake_admission);
    GList *repos = seaf_repo_manager_get_repo_list (seaf->repo_mgr, -1, -1);
    for (GList *it = repos; it; it = it->next) {
        SeafRepo *other = it->data;
        if (!other->worktree)
            continue;
        char *base = g_utf8_casefold (other->worktree, -1);
        g_strdelimit (base, "\\", '/');
        size_t len = strlen (base);
        if (len && g_str_has_prefix (candidate, base) &&
            (base[len-1] == '/' || !candidate[len] || candidate[len] == '/'))
            ok = FALSE;
        g_free (base);
    }
    g_list_free (repos);
    g_rec_mutex_unlock (&seaf->sync_mgr->wake_admission);
    g_free (candidate);
    return ok;
}

static gboolean
open_review_file (const char *path, HANDLE *out, gboolean allow_missing, gboolean writable)
{
    wchar_t *wide = win32_long_path (path);
    if (!wide)
        return FALSE;
    HANDLE h = CreateFileW (wide, GENERIC_READ | (writable ? DELETE : 0),
                            FILE_SHARE_READ, NULL, OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    DWORD err = GetLastError ();
    g_free (wide);
    if (h == INVALID_HANDLE_VALUE)
        return allow_missing && err == ERROR_FILE_NOT_FOUND;

    *out = h;
    BY_HANDLE_FILE_INFORMATION attr;
    union { FILE_STREAM_INFO stream; BYTE bytes[1024]; } streams;
    if (GetFileType (h) != FILE_TYPE_DISK ||
        !GetFileInformationByHandle (h, &attr) || attr.nNumberOfLinks != 1 ||
        (writable && (attr.dwFileAttributes & FILE_ATTRIBUTE_READONLY)) ||
        (attr.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT |
                                  FILE_ATTRIBUTE_ENCRYPTED)) ||
        !GetFileInformationByHandleEx (h, FileStreamInfo, &streams, sizeof streams) ||
        streams.stream.NextEntryOffset != 0 ||
        streams.stream.StreamNameLength != sizeof (L"::$DATA") - sizeof (wchar_t) ||
        memcmp (streams.stream.StreamName, L"::$DATA", sizeof (L"::$DATA") - sizeof (wchar_t)))
        return FALSE;
    return TRUE;
}

static HANDLE
new_review_file (const char *path, gboolean temporary)
{
    wchar_t *wide = win32_long_path (path);
    if (!wide)
        return INVALID_HANDLE_VALUE;
    HANDLE output = CreateFileW (wide, GENERIC_READ | GENERIC_WRITE | (temporary ? DELETE : 0),
                                 FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    g_free (wide);
    return output;
}

static gboolean
review_bytes (HANDLE source, HANDLE output, char digest[65])
{
    if (source == INVALID_HANDLE_VALUE) {
        strcpy (digest, "-");
        return output == INVALID_HANDLE_VALUE;
    }
    LARGE_INTEGER zero = {0};
    if (!SetFilePointerEx (source, zero, NULL, FILE_BEGIN))
        return FALSE;
    GChecksum *sum = g_checksum_new (G_CHECKSUM_SHA256);
    BYTE *buf = g_malloc (128 * 1024);
    DWORD got, written;
    gboolean ok = FALSE;
    while (ReadFile (source, buf, 128 * 1024, &got, NULL)) {
        if (!got) {
            strcpy (digest, g_checksum_get_string (sum));
            ok = TRUE;
            break;
        }
        g_checksum_update (sum, buf, got);
        if (output != INVALID_HANDLE_VALUE &&
            (!WriteFile (output, buf, got, &written, NULL) || written != got))
            break;
    }
    g_checksum_free (sum);
    g_free (buf);
    return ok;
}

static gboolean
save_review_copy (HANDLE src, const char *dst, const char *expected, HANDLE *copy,
                  gboolean temporary)
{
    *copy = new_review_file (dst, temporary);
    char first[65], readback[65];
    return *copy != INVALID_HANDLE_VALUE &&
        review_bytes (src, *copy, first) && !strcmp (first, expected) &&
        FlushFileBuffers (*copy) &&
        review_bytes (*copy, INVALID_HANDLE_VALUE, readback) && !strcmp (readback, expected);
}

/* No ReplaceIfExists. Source is the already verified and still open file,
 * never a path that can be redirected between comparison and rename. */
static gboolean
review_move (HANDLE source, const char *target)
{
    wchar_t *wide = win32_long_path (target);
    if (!wide)
        return FALSE;
    DWORD bytes = (DWORD)(wcslen (wide) * sizeof (wchar_t));
    FILE_RENAME_INFO *info = g_malloc0 (sizeof (*info) + bytes);
    info->FileNameLength = bytes;
    memcpy (info->FileName, wide, bytes);
    gboolean ok = SetFileInformationByHandle (source, FileRenameInfo, info,
                                               sizeof (*info) + bytes);
    g_free (info);
    g_free (wide);
    return ok;
}

static gboolean
review_dispose (HANDLE file)
{
    FILE_DISPOSITION_INFO info = { TRUE };
    return SetFileInformationByHandle (file, FileDispositionInfo, &info, sizeof info);
}

static gboolean
save_review_receipt (const char *folder, const char *path, const char *target,
                     const char *local, const char *backup, const char *incoming)
{
    json_t *receipt = json_pack ("{s:s,s:s,s:s,s:s,s:s}", "path", path,
                                  "incoming_id", target, "local_sha256", local,
                                  "backup_sha256", backup, "incoming_sha256", incoming);
    if (!receipt)
        return FALSE;
    char *text = json_dumps (receipt, JSON_INDENT (2));
    json_decref (receipt);
    if (!text)
        return FALSE;
    char *name = g_build_filename (folder, "details.json", NULL);
    HANDLE file = new_review_file (name, FALSE);
    DWORD written;
    gboolean ok = file != INVALID_HANDLE_VALUE &&
        WriteFile (file, text, (DWORD)strlen (text), &written, NULL) &&
        written == strlen (text) && FlushFileBuffers (file);
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle (file);
    g_free (name);
    free (text);
    return ok;
}

/* Resolve only a confirmed tuple, or a redundant pair where the local
 * bytes still match the original base / incoming object. Capture and
 * verify both old versions before allowing any change in the worktree.
 * The incoming data is checked against the exact index object and copied
 * to an ignored sibling on the destination volume for a no-replace move. */
static gboolean
recover_incoming (SeafRepo *repo, LockedFile *locked, const char *path,
                  const char *full, const char *backup, struct cache_entry *ce,
                  const char *file_id, SeafileCrypt *crypt, SeafBranch *master,
                  CheckoutBlockAux *aux, const char *approval)
{
    gboolean ok = FALSE, conflicted = FALSE, published = FALSE;
    HANDLE src = INVALID_HANDLE_VALUE, bak = INVALID_HANDLE_VALUE;
    HANDLE safe_src = INVALID_HANDLE_VALUE, safe_bak = INVALID_HANDLE_VALUE;
    HANDLE fresh = INVALID_HANDLE_VALUE, staged = INVALID_HANDLE_VALUE;
    GPtrArray *pins = g_ptr_array_new ();
    char local[65], prior[65], incoming[65], check[65];
    char *destination = seaf_sync_manager_recovery_dir (seaf->sync_mgr, repo->id);
    char *version = gen_uuid ();
    char *dir = g_path_get_dirname (full);
    char *folder = g_build_filename (destination, version, NULL);
    char *saved_local = g_build_filename (folder, "local", NULL);
    char *saved_backup = g_build_filename (folder, "backup.sbak", NULL);
    char *saved_incoming = g_build_filename (folder, "incoming", NULL);
    char *stage = g_strconcat (dir, "/.", version, ".incoming.sbak", NULL);
    char *old = g_strconcat (dir, "/.", version, ".old.sbak", NULL);
    char *observed = NULL;
    SeafStat st;
    /* Storing a readable copy outside an encrypted worktree always needs
     * explicit confirmation, even for an otherwise redundant backup. */
    if ((repo->encrypted && !approval) ||
        !open_review_file (full, &src, TRUE, FALSE) ||
        !open_review_file (backup, &bak, TRUE, FALSE) ||
        !review_bytes (src, INVALID_HANDLE_VALUE, local) ||
        !review_bytes (bak, INVALID_HANDLE_VALUE, prior))
        goto finish;

    observed = g_strconcat (file_id, ":", local, ":", prior, NULL);
    if (approval && strcmp (approval, observed))
        goto finish;
    if (!approval && (src == INVALID_HANDLE_VALUE || strcmp (local, prior)))
        goto finish;

    gboolean current = FALSE;
    if (src != INVALID_HANDLE_VALUE) {
        if (seaf_stat (full, &st) < 0)
            goto finish;
        current = compare_file_content (full, &st, ce->sha1, crypt, repo->version) == 0;
        if (!approval && !current &&
            !matches_locked_base (locked, full, &st, crypt, repo->version))
            goto finish;
    }
    if (!recovery_outside_libraries (destination) ||
        !pin_directories (pins, folder, TRUE, TRUE))
        goto finish;

    if (src != INVALID_HANDLE_VALUE &&
        !save_review_copy (src, saved_local, local, &safe_src, FALSE))
        goto finish;
    if (bak != INVALID_HANDLE_VALUE && strcmp (local, prior) &&
        !save_review_copy (bak, saved_backup, prior, &safe_bak, FALSE))
        goto finish;

    if (current) {
        strcpy (incoming, local);
    } else {
        if (seaf_repo_manager_checkout_file (repo, file_id, saved_incoming, ce->ce_mode,
                                             ce->ce_mtime.sec, crypt, path, master->commit_id,
                                             FALSE, &conflicted,
                                             repo->username ? repo->username : repo->email,
                                             aux) < 0 || conflicted ||
            !open_review_file (saved_incoming, &fresh, FALSE, FALSE) ||
            seaf_stat (saved_incoming, &st) < 0 ||
            compare_file_content (saved_incoming, &st, ce->sha1, crypt, repo->version) ||
            !review_bytes (fresh, INVALID_HANDLE_VALUE, incoming) ||
            !save_review_copy (fresh, stage, incoming, &staged, TRUE))
            goto finish;
        FILETIME modified;
        if (!GetFileTime (fresh, NULL, NULL, &modified) ||
            !SetFileTime (staged, NULL, NULL, &modified))
            goto finish;
    }
    if (!save_review_receipt (folder, path, file_id, local, prior, incoming))
        goto finish;

    /* Get DELETE access only on the verified directory entries. Rehash
     * after reopening to reject content swaps, including same-size edits
     * with the original timestamp, before committing the replacement. */
    if (src != INVALID_HANDLE_VALUE)
        CloseHandle (src);
    if (bak != INVALID_HANDLE_VALUE)
        CloseHandle (bak);
    src = bak = INVALID_HANDLE_VALUE;
    if (!open_review_file (full, &src, TRUE, !current) ||
        !open_review_file (backup, &bak, TRUE, TRUE) ||
        !review_bytes (src, INVALID_HANDLE_VALUE, check) || strcmp (check, local) ||
        !review_bytes (bak, INVALID_HANDLE_VALUE, check) || strcmp (check, prior))
        goto finish;
    if (!current) {
        if (src != INVALID_HANDLE_VALUE && !review_move (src, old))
            goto finish;
        if (!review_move (staged, full)) {
            if (src != INVALID_HANDLE_VALUE && !review_move (src, full))
                seaf_warning ("Original retained under %s and %s.\n", old, saved_local);
            goto finish;
        }
        published = TRUE;
        if (src != INVALID_HANDLE_VALUE && !review_dispose (src))
            goto finish;
    }
    if (bak != INVALID_HANDLE_VALUE && !review_dispose (bak))
        goto finish;
    ok = TRUE;

finish:
    if (staged != INVALID_HANDLE_VALUE && !published)
        review_dispose (staged);
    HANDLE files[] = {src, bak, safe_src, safe_bak, staged, fresh};
    for (guint i = 0; i < G_N_ELEMENTS (files); ++i)
        if (files[i] != INVALID_HANDLE_VALUE)
            CloseHandle (files[i]);
    release_pins (pins);
    g_free (observed);
    g_free (old);
    g_free (stage);
    g_free (saved_incoming);
    g_free (saved_backup);
    g_free (saved_local);
    g_free (folder);
    g_free (dir);
    g_free (version);
    g_free (destination);
    return ok;
}

#endif
