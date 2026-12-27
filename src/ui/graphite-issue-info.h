#pragma once
#include <QtCore>
#if defined(_MSC_VER)
#include "include/seafile-error.h"
#else
#include <seafile/seafile-error.h>
#endif

namespace GraphiteIssues {
inline QString tr(const char *s) { return QCoreApplication::translate("GraphiteIssues",s); }

// URLs are transport metadata. Only a supported web library route or an
// explicitly named library path is evidence of a filename. Never guess from
// the last component of an opaque transfer link or expose its credentials.
inline QString safeLabel(const QString &raw)
{
    if (raw.contains("://") || raw.contains(QRegularExpression(
        R"((?:^|\s)(?:https?:|file:|bearer\s|token\s)|(?:[?&]|\b)(?:auth|token|signature|password|key)=|[\x00-\x1f\x7f])",
        QRegularExpression::CaseInsensitiveOption))) return {};
    return raw.trimmed();
}

inline QString pathText(const QString &raw, const QString &repoId = {})
{
    QString text=raw;
    if (raw.contains("://")) {
        const QUrl u(raw,QUrl::StrictMode);
        if (!u.isValid() || u.host().isEmpty() || (u.scheme()!="https" && u.scheme()!="http")) return {};
        const QString route=u.path(QUrl::FullyDecoded);
        static const QRegularExpression fileRoute(
            R"((?:^|/)(?:lib|library)/([0-9A-Fa-f-]{36})/(?:file|dir)/(.+)$)");
        const auto match=fileRoute.match(route);
        auto sameRepo = [&repoId](const QString &uuid) {
            return !QUuid(uuid).isNull() && (repoId.isEmpty() || QUuid(uuid)==QUuid(repoId));
        };
        if (match.hasMatch()) {
            if (!sameRepo(match.captured(1))) return {};
            text=match.captured(2);
        }
        else {
            static const QRegularExpression apiRoute(
                R"((?:^|/)(?:api2|api/v2\.1)/repos/([0-9A-Fa-f-]{36})/(?:file|dir|file/detail|file/history)/?$)");
            if (!sameRepo(apiRoute.match(route).captured(1))) return {};
            text=QUrlQuery(u).queryItemValue("p",QUrl::FullyDecoded);
        }
    }
    text.replace('\\','/');
    if (text.startsWith("//") || text.contains(QRegularExpression(R"([:\x00-\x1f\x7f?*<>|"])")))return {};
    if (text.startsWith('/')) text.remove(0,1);
    if (text.endsWith('/')) text.chop(1);
    if (text.isEmpty()) return {};
    for (const QString &part:text.split('/')) {
        if (part.isEmpty() || part=="." || part==".." || part.endsWith('.') || part!=part.trimmed()) return {};
    }
    return safeLabel(text);
}

// A completed task can still carry a file error. In particular, 0 is
// FILE_LOCKED_BY_APP, while 29 means that the task reported no error.
inline bool taskReport(int c) { return c>=0 && c!=SYNC_ERROR_ID_NO_ERROR; }
inline bool isConflict(int c) { return c==SYNC_ERROR_ID_CONFLICT || c==SYNC_ERROR_ID_CASE_CONFLICT; }
inline bool isConnection(int c) { return c>=SYNC_ERROR_ID_NETWORK && c<=SYNC_ERROR_ID_SERVER; }
inline bool isPermission(int c) { return c>=SYNC_ERROR_ID_FOLDER_PERM_DENIED && c<=SYNC_ERROR_ID_NO_WRITE_PERMISSION; }
inline bool inaccessible(int c) {
    return (c>=0 && c<=6 && c!=SYNC_ERROR_ID_INDEX_ERROR) || c==SYNC_ERROR_ID_INVALID_PATH_ON_WINDOWS ||
           c==SYNC_ERROR_ID_CHECKOUT_FILE || c==SYNC_ERROR_ID_WATCH_FAILED || c==SYNC_ERROR_ID_WRITE_LOCAL_DATA;
}
inline QString category(int c)
{
    if (isConflict(c)) return tr("Conflict");
    if (isConnection(c)) return tr("Connection problem");
    if (isPermission(c)) return tr("Permission denied");
    if (inaccessible(c)) return tr("File or folder inaccessible");
    if (c==SYNC_ERROR_ID_QUOTA_FULL) return tr("Storage full");
    if (c==SYNC_ERROR_ID_DEL_CONFIRMATION_PENDING) return tr("Confirmation pending");
    if (c==SYNC_ERROR_ID_STOPPED_BY_LOGOUT) return tr("Sign-in required");
    return tr("Sync failure");
}
inline QString reason(int c)
{
    switch(c) {
    case SYNC_ERROR_ID_CONFLICT: return tr("Seafile reported conflicting changes and could not combine the versions automatically.");
    case SYNC_ERROR_ID_CASE_CONFLICT: return tr("Two names differ only in capitalization. Windows may treat them as the same path.");
    case SYNC_ERROR_ID_FILE_LOCKED_BY_APP: return tr("An application has the local file open or locked.");
    case SYNC_ERROR_ID_FOLDER_LOCKED_BY_APP: return tr("An application is using this local folder.");
    case SYNC_ERROR_ID_FILE_LOCKED: return tr("The file is locked for editing.");
    case SYNC_ERROR_ID_PATH_END_SPACE_PERIOD: return tr("The name ends in a space or period that Windows cannot store.");
    case SYNC_ERROR_ID_INVALID_PATH:
    case SYNC_ERROR_ID_PATH_INVALID_CHARACTER:
    case SYNC_ERROR_ID_INVALID_PATH_ON_WINDOWS: return tr("The path or name cannot be used on this device.");
    case SYNC_ERROR_ID_UPDATE_TO_READ_ONLY_REPO: return tr("This library is read-only. Local edits cannot be uploaded.");
    case SYNC_ERROR_ID_FOLDER_PERM_DENIED: return tr("This account lacks permission for the folder.");
    case SYNC_ERROR_ID_NO_WRITE_PERMISSION: return tr("This account does not have write access.");
    case SYNC_ERROR_ID_PERM_NOT_SYNCABLE: return tr("The library permissions do not allow synchronization.");
    case SYNC_ERROR_ID_ACCESS_DENIED: return tr("Access to the requested file or library was denied.");
    case SYNC_ERROR_ID_QUOTA_FULL: return tr("The server reports that the storage quota is full.");
    case SYNC_ERROR_ID_RESOLVE_PROXY: return tr("The configured proxy address could not be resolved.");
    case SYNC_ERROR_ID_RESOLVE_HOST: return tr("The server name could not be resolved.");
    case SYNC_ERROR_ID_CONNECT:
    case SYNC_ERROR_ID_NETWORK: return tr("The client could not reach the server.");
    case SYNC_ERROR_ID_SSL: return tr("The secure connection could not be established.");
    case SYNC_ERROR_ID_TX: return tr("The network transfer was interrupted.");
    case SYNC_ERROR_ID_TX_TIMEOUT: return tr("The server did not respond before the transfer timed out.");
    case SYNC_ERROR_ID_UNHANDLED_REDIRECT: return tr("The server redirected the request to an unsupported location.");
    case SYNC_ERROR_ID_SERVER: return tr("The server returned an error while handling the request.");
    case SYNC_ERROR_ID_WRITE_LOCAL_DATA: return tr("Seafile could not write local data.");
    case SYNC_ERROR_ID_SERVER_REPO_DELETED: return tr("The library is no longer available on the server.");
    case SYNC_ERROR_ID_LOCAL_DATA_CORRUPT: return tr("The client detected damaged local sync data.");
    case SYNC_ERROR_ID_SERVER_REPO_CORRUPT: return tr("The server reported damaged library data.");
    case SYNC_ERROR_ID_NOT_ENOUGH_MEMORY: return tr("There was not enough memory to complete synchronization.");
    case SYNC_ERROR_ID_INDEX_ERROR: return tr("The local library index could not be updated.");
    case SYNC_ERROR_ID_REMOVE_UNCOMMITTED_FOLDER: return tr("A folder that may contain unsent edits was moved to seafile-recycle-bin.");
    case SYNC_ERROR_ID_LIBRARY_TOO_LARGE: return tr("The library exceeds the supported size limit.");
    case SYNC_ERROR_ID_TOO_MANY_FILES: return tr("The library exceeds the supported file count.");
    case SYNC_ERROR_ID_CHECKOUT_FILE: return tr("The server file could not be written to the local folder.");
    case SYNC_ERROR_ID_DEL_CONFIRMATION_PENDING: return tr("Seafile is waiting for a decision about a large deletion.");
    case SYNC_ERROR_ID_BLOCK_MISSING: return tr("A required block of file data was missing.");
    case SYNC_ERROR_ID_CORRUPTED_ENC_KEY: return tr("Seafile could not use the encryption key for this library.");
    case SYNC_ERROR_ID_WATCH_FAILED: return tr("Seafile could not monitor changes to the local folder.");
    case SYNC_ERROR_ID_STOPPED_BY_LOGOUT: return tr("Synchronization stopped when the account signed out.");
    default: return tr("Seafile reported a sync failure without a more specific reason.");
    }
}
inline QString guidance(int c)
{
    if (c==SYNC_ERROR_ID_CASE_CONFLICT)
        return tr("Preserve both copies outside the sync folder. Compare the names on the server before choosing distinct names.");
    if (isConflict(c))
        return tr("Keep both copies. Compare the local folder with the file and its history on the server. Save a separate backup before merging any edits.");
    if (c==SYNC_ERROR_ID_REMOVE_UNCOMMITTED_FOLDER)
        return tr("Check seafile-recycle-bin. Back up the folder separately and compare its files with the server before restoring anything.");
    if (c==SYNC_ERROR_ID_SSL)
        return tr("Verify the server address, device clock and certificate with the administrator. Keep certificate verification enabled.");
    if (isConnection(c))
        return tr("Check the network, VPN and server address. Refresh after reconnecting and verify the transfer completes.");
    if (isPermission(c))
        return tr("Save a separate copy of unsent edits. Ask the library owner to check your access before trying again.");
    if (c==SYNC_ERROR_ID_FILE_LOCKED || c==SYNC_ERROR_ID_FILE_LOCKED_BY_APP || c==SYNC_ERROR_ID_FOLDER_LOCKED_BY_APP)
        return tr("Save changes, close the application using the item or ask the lock owner to release it. Recheck the sync state.");
    if (c==SYNC_ERROR_ID_INVALID_PATH || c==SYNC_ERROR_ID_PATH_END_SPACE_PERIOD ||
        c==SYNC_ERROR_ID_PATH_INVALID_CHARACTER || c==SYNC_ERROR_ID_INVALID_PATH_ON_WINDOWS)
        return tr("Check the full name, path length and Windows naming rules. Back up the file before correcting its name.");
    if (c==SYNC_ERROR_ID_DEL_CONFIRMATION_PENDING)
        return tr("Review the pending deletion prompt. Leave the decision pending if you do not recognize the changes.");
    if (c==SYNC_ERROR_ID_QUOTA_FULL)
        return tr("Check the account quota with your server administrator. Changing a display budget cannot increase the quota.");
    if (c==SYNC_ERROR_ID_STOPPED_BY_LOGOUT) return tr("Sign in from the account menu and verify the selected library.");
    if (inaccessible(c)) return tr("Check that the local folder is accessible, writable and has enough free space.");
    return tr("Keep unsent edits in a separate backup. Check the library and error history before retrying. Share the error code with your administrator.");
}
} // namespace GraphiteIssues
