#include <winsock2.h>
#include <windows.h>
#include <io.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <fcntl.h>
#include <ctype.h>
#include <userenv.h>

#include <string>
#include <QMutexLocker>
#include <QScopedPointer>
#include <QList>
#include <QVector>
#include <QDir>
#include <QTimer>
#include <QDateTime>
#include <QDebug>

#include "filebrowser/file-browser-requests.h"
#include "filebrowser/sharedlink-dialog.h"
#include "filebrowser/seafilelink-dialog.h"
#include "filebrowser/uploadlink-dialog.h"
#include "ui/private-share-dialog.h"
#include "rpc/rpc-client.h"
#include "rpc/clone-task.h"
#include "repo-service.h"
#include "connection-state.h"
#include "api/api-error.h"
#include "seafile-applet.h"
#include "daemon-mgr.h"
#include "account-mgr.h"
#include "settings-mgr.h"
#include "utils/utils.h"
#include "utils/file-utils.h"
#include "utils/utils-win.h"
#include "auto-login-service.h"
#include "ext-handler.h"

namespace {

const char *kSeafExtPipeName = "\\\\.\\pipe\\seafile_ext_pipe_";
const int kPipeBufSize = 1024;

const quint64 kReposInfoCacheMSecs = 2000;

bool
extPipeReadN (HANDLE pipe, void *buf, size_t len)
{
    DWORD bytes_read;
    bool success = ReadFile(
        pipe,                  // handle to pipe
        buf,                   // buffer to receive data
        (DWORD)len,            // size of buffer
        &bytes_read,           // number of bytes read
        NULL);                 // not overlapped I/O

    if (!success || bytes_read != (DWORD)len) {
        DWORD error = GetLastError();
        if (error == ERROR_BROKEN_PIPE) {
            qDebug("[ext] connection closed by extension\n");
        } else {
            qWarning("[ext] Failed to read command from extension(), "
                     "error code %lu\n", error);
        }
        return false;
    }

    return true;
}

bool
extPipeWriteN(HANDLE pipe, void *buf, size_t len)
{
    DWORD bytes_written;
    bool success = WriteFile(
        pipe,                  // handle to pipe
        buf,                   // buffer to receive data
        (DWORD)len,            // size of buffer
        &bytes_written,        // number of bytes written
        NULL);                 // not overlapped I/O

    if (!success || bytes_written != (DWORD)len) {
        DWORD error = GetLastError();
        if (error == ERROR_BROKEN_PIPE) {
            qDebug("[ext] connection closed by extension\n");
        } else {
            qWarning("[ext] Failed to read command from extension(), "
                     "error code %lu\n", error);
        }
        return false;
    }

    FlushFileBuffers(pipe);
    return true;
}

/**
 * Replace "\" with "/", and remove the trailing slash
 */
QString normalizedPath(const QString& path)
{
    QString p = QDir::fromNativeSeparators(path);
    if (p.endsWith("/")) {
        p = p.left(p.size() - 1);
    }
    return p;
}

std::string formatErrorMessage()
{
    DWORD error_code = ::GetLastError();
    if (error_code == 0) {
        return "no error";
    }
    char buf[256] = {0};
    ::FormatMessage(FORMAT_MESSAGE_FROM_SYSTEM,
                    NULL,
                    error_code,
                    MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                    buf,
                    sizeof(buf) - 1,
                    NULL);
    return buf;
}

QString repoStatus(const LocalRepo& repo)
{
    QString status = "normal";
    if (!repo.auto_sync) {
        status = "paused";
    } else if (repo.sync_state == LocalRepo::SYNC_STATE_ING) {
        status = "syncing";
    } else if (repo.sync_state == LocalRepo::SYNC_STATE_ERROR) {
        status = "error";
    }

    // qDebug("repo %s (%s, %s): %s", repo.name.toUtf8().data(),
    //        repo.sync_state_str.toUtf8().data(),
    //        repo.sync_error_str.toUtf8().data(),
    //        status.toUtf8().data());

    return status;
}

bool networkSyncError(int error)
{
    return error == SYNC_ERROR_ID_NETWORK || error == SYNC_ERROR_ID_RESOLVE_PROXY ||
        error == SYNC_ERROR_ID_RESOLVE_HOST || error == SYNC_ERROR_ID_CONNECT ||
        error == SYNC_ERROR_ID_TX_TIMEOUT;
}

SelectiveOverlay::Status selectiveRepoStatus(const LocalRepo& repo)
{
    using Status = SelectiveOverlay::Status;
    if (!repo.isValid())
        return Status::Disconnected;
    if (repo.worktree_invalid || networkSyncError(repo.sync_error_code))
        return Status::Offline;
    if (repo.sync_state == LocalRepo::SYNC_STATE_ERROR || repo.sync_error_code != SYNC_ERROR_ID_NO_ERROR)
        return Status::Error;
    if (!repo.auto_sync)
        return Status::Paused;
    switch (repo.sync_state) {
    case LocalRepo::SYNC_STATE_DONE: return Status::Synced;
    case LocalRepo::SYNC_STATE_ING:
    case LocalRepo::SYNC_STATE_INIT: return Status::Syncing;
    default: return Status::Waiting;
    }
}

bool readSelectiveJobs(SeafileRpcClient* rpc, const SelectiveOverlay::Root& root,
                       const std::vector<CloneTask>& tasks, SelectiveOverlay::Status* status,
                       QStringList* registeredWorktrees)
{
    using namespace SelectiveOverlay;
    *status = Status::Disconnected;
    LocalRepo whole;
    if (rpc->readOverlayRepo(root.parentId, &whole, false) < 0)
        return false;
    if (whole.isValid())
        return true;

    QMap<QString, const CloneTask*> queued;
    for (const auto& task : tasks) {
        if (!task.isDisplayable())
            continue;
        if (task.repo_id == root.parentId && task.state != "error")
            return true;
        if (root.children.contains(task.repo_id))
            queued.insert(task.repo_id, &task);
    }
    for (auto it = root.children.cbegin(); it != root.children.cend(); ++it) {
        const CloneTask* task = queued.value(it.key());
        if (task && matchesWorktree(it.value(), task->worktree)) {
            const Status pending = task->state != "error" ? Status::Syncing
                : networkSyncError(task->error_code) ? Status::Offline : Status::Error;
            *status = aggregate(*status, pending);
            continue;
        }

        LocalRepo child;
        if (rpc->readOverlayRepo(it.key(), &child, true) < 0)
            return false;
        if (child.isValid() && matchesWorktree(it.value(), child.worktree)) {
            *status = aggregate(*status, selectiveRepoStatus(child));
            registeredWorktrees->append(it.value());
        }
    }
    return true;
}

void notifySelectivePaths(const QSet<QString>& paths)
{
    for (const auto& path : paths) {
        const QString native = QDir::toNativeSeparators(path);
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSHNOWAIT,
                       reinterpret_cast<LPCWSTR>(native.utf16()), nullptr);
    }
}

QString translateHttpErrorCode(const ApiError& error, const QString& req_type) {
    QString error_msg;
    if ( error.httpErrorCode() == 400 ) {
        error_msg = QObject::tr("path or repo_id invalid.");
    } else if ( error.httpErrorCode() == 403 ) {
        if (req_type == "shared link") {
            error_msg = QObject::tr("no permissions to create a shared link");
        } else if (req_type == "upload link") {
            error_msg = QObject::tr("no permissions to create a upload link");
        } else if (req_type == "internal link") {
            error_msg = QObject::tr("no permissions to create an internal link");
        }
    } else if ( error.httpErrorCode() == 404 ) {
        error_msg = QObject::tr("the file or folder or library could not be found.");
    } else if ( error.httpErrorCode() == 500 ) {
        error_msg = QObject::tr("internal Server Error");
    } else {
        error_msg = QObject::tr("unknown error");
    }
    return error_msg;
}

} // namespace


SINGLETON_IMPL(SeafileExtensionHandler)

SeafileExtensionHandler::SeafileExtensionHandler()
: started_(false)
{
    listener_thread_ = new ExtConnectionListenerThread;

    connect(listener_thread_, SIGNAL(generateShareLink(const QString&, const QString&, bool, bool)),
            this, SLOT(generateShareLink(const QString&, const QString&, bool, bool)));

    connect(listener_thread_, SIGNAL(lockFile(const QString&, const QString&, bool)),
            this, SLOT(lockFile(const QString&, const QString&, bool)));

    connect(listener_thread_, SIGNAL(privateShare(const QString&, const QString&, bool)),
            this, SLOT(privateShare(const QString&, const QString&, bool)));

    connect(listener_thread_, SIGNAL(openUrlWithAutoLogin(const QUrl&)),
            this, SLOT(openUrlWithAutoLogin(const QUrl&)));

    connect(listener_thread_, SIGNAL(showLockedBy(const QString&, const QString&)),
            this, SLOT(showLockedBy(const QString&, const QString&)));

    connect(listener_thread_, SIGNAL(getUploadLink(const QString&, const QString&)),
            this, SLOT(getUploadLink(const QString&, const QString&)));
}

void SeafileExtensionHandler::start()
{
    auto* cache = ReposInfoCache::instance();
    cache->start();
    auto* service = RepoService::instance();
    connect(service, &RepoService::selectiveOverlayMappingsChanged,
            this, &SeafileExtensionHandler::refreshSelectiveOverlayRoots);
    connect(service, &RepoService::localRepoSnapshotObserved,
            this, &SeafileExtensionHandler::onLocalRepoSnapshotObserved);
    connect(seafApplet->accountManager(), &AccountManager::accountsChanged,
            this, &SeafileExtensionHandler::refreshSelectiveOverlayRoots);
    connect(ConnectionState::instance(), &ConnectionState::changed,
            this, &SeafileExtensionHandler::refreshSelectiveOverlayConnectivity);
    const auto refreshAfterDaemonChange = [cache] {
        notifySelectivePaths(cache->selectiveOverlayPaths());
    };
    connect(seafApplet->settingsManager(), &SettingsManager::autoSyncChanged, this, refreshAfterDaemonChange);
    connect(seafApplet->daemonManager(), &DaemonManager::daemonDead, this, refreshAfterDaemonChange);
    connect(seafApplet->daemonManager(), &DaemonManager::daemonRestarted, this, [this, refreshAfterDaemonChange] {
        connectSelectiveOverlayRpc();
        refreshAfterDaemonChange();
    });
    connectSelectiveOverlayRpc();
    refreshSelectiveOverlayConnectivity();
    listener_thread_->start();
    started_ = true;
    refreshSelectiveOverlayRoots();
}

void SeafileExtensionHandler::connectSelectiveOverlayRpc()
{
    auto* rpc = seafApplet->rpcClient();
    connect(rpc, &SeafileRpcClient::localRepoObserved,
            this, &SeafileExtensionHandler::onLocalRepoStateObserved);
    connect(rpc, &SeafileRpcClient::cloneTasksObserved,
            this, &SeafileExtensionHandler::onCloneTasksObserved);
    connect(rpc, &SeafileRpcClient::localRepoDisconnected, this, [this](const QString& repoId) {
        onLocalRepoStateObserved(repoId, LocalRepo());
    });
}

void SeafileExtensionHandler::refreshSelectiveOverlayRoots()
{
    auto* cache = ReposInfoCache::instance();
    notifySelectivePaths(cache->setSelectiveOverlayRoots(RepoService::instance()->selectiveOverlayRoots()));
}

void SeafileExtensionHandler::refreshSelectiveOverlayConnectivity()
{
    QSet<QString> offline;
    auto* connection = ConnectionState::instance();
    for (const auto& account : seafApplet->accountManager()->accounts()) {
        if (connection->state(account) == ConnectionState::Offline) {
            offline.insert(SelectiveOverlay::accountKey(account.serverUrl.toEncoded(), account.username.toUtf8()));
        }
    }
    notifySelectivePaths(ReposInfoCache::instance()->setSelectiveOfflineAccounts(offline));
}

void SeafileExtensionHandler::notifySelectiveRepoChanged(const QString& repoId)
{
    if (started_ && !repoId.isEmpty())
        notifySelectivePaths(ReposInfoCache::instance()->selectiveOverlayPaths(repoId));
}

void SeafileExtensionHandler::onLocalRepoStateObserved(const QString& repoId, const LocalRepo& repo)
{
    const auto paths = ReposInfoCache::instance()->selectiveOverlayPaths(repoId);
    if (paths.isEmpty())
        return;

    const int status = static_cast<int>(selectiveRepoStatus(repo));
    if (selective_repo_status_.value(repoId, -1) == status)
        return;
    selective_repo_status_.insert(repoId, status);
    notifySelectivePaths(paths);
}

void SeafileExtensionHandler::onLocalRepoSnapshotObserved(const std::vector<LocalRepo>& repos)
{
    auto* cache = ReposInfoCache::instance();
    const auto roots = cache->selectiveOverlayRoots();
    QSet<QString> ids;
    for (const auto& root : roots) {
        ids.insert(root.parentId);
        for (auto it = root.children.cbegin(); it != root.children.cend(); ++it)
            ids.insert(it.key());
    }
    QHash<QString, QString> worktrees;
    QSet<QString> paths;
    for (const auto& repo : repos) {
        if (!ids.contains(repo.id))
            continue;
        const QString path = repo.worktree_invalid ? QString() : repo.worktree;
        worktrees.insert(repo.id, path);
        if (!selective_worktrees_.contains(repo.id) || selective_worktrees_.value(repo.id) != path)
            paths.unite(cache->selectiveOverlayPaths(repo.id));
    }
    for (auto it = selective_worktrees_.cbegin(); it != selective_worktrees_.cend(); ++it) {
        if (!worktrees.contains(it.key()))
            paths.unite(cache->selectiveOverlayPaths(it.key()));
    }
    selective_worktrees_ = worktrees;
    notifySelectivePaths(paths);
}

void SeafileExtensionHandler::onCloneTasksObserved(const std::vector<CloneTask>& tasks)
{
    auto* cache = ReposInfoCache::instance();
    QHash<QString, QString> states;
    QSet<QString> paths;
    for (const auto& task : tasks) {
        const auto targets = cache->selectiveOverlayPaths(task.repo_id);
        if (!task.isDisplayable() || targets.isEmpty())
            continue;
        const QString status = task.state == "error" ? QString::number(task.error_code) : QStringLiteral("syncing");
        states.insert(task.repo_id, status);
        if (selective_clone_status_.value(task.repo_id) != status)
            paths.unite(targets);
    }
    for (auto it = selective_clone_status_.cbegin(); it != selective_clone_status_.cend(); ++it) {
        if (!states.contains(it.key()))
            paths.unite(cache->selectiveOverlayPaths(it.key()));
    }
    selective_clone_status_ = states;
    notifySelectivePaths(paths);
}

void SeafileExtensionHandler::stop()
{
    if (started_) {
        // Before seafile client exits, tell the shell to clean all the file
        // status icons
        SHChangeNotify (SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    }
}

void SeafileExtensionHandler::generateShareLink(const QString& repo_id,
                                                const QString& path_in_repo,
                                                bool is_file,
                                                bool internal)
{
    // qDebug("path_in_repo: %s", path_in_repo.toUtf8().data());
    const Account account = seafApplet->accountManager()->getAccountByRepo(repo_id);
    if (!account.isValid()) {
        return;
    }

    if (internal) {
        QString path = path_in_repo;
        if (!is_file && !path.endsWith("/")) {
            path += "/";
        }
        GetSmartLinkRequest *req = new GetSmartLinkRequest(account, repo_id, path, !is_file);
        connect(req, SIGNAL(success(const QString&, const QString&)),
                this, SLOT(onGetSmartLinkSuccess(const QString&, const QString&)));
        connect(req, SIGNAL(failed(const ApiError&)),
                this, SLOT(onGetSmartLinkFailed(const ApiError&)));

        req->send();
    } else {
        QString encoded_path_in_repo = path_in_repo.toUtf8().toPercentEncoding();
        GetSharedLinkRequest *req = new GetSharedLinkRequest(
            account, repo_id, encoded_path_in_repo);

        connect(req, &GetSharedLinkRequest::success,
                this, &SeafileExtensionHandler::onShareLinkGenerated);
        connect(req, &GetSharedLinkRequest::failed,
                this, &SeafileExtensionHandler::onGetSharedLinkFailed);

        req->send();
    }
}

void SeafileExtensionHandler::onGetSmartLinkSuccess(const QString& smart_link, const QString& protocol_link)
{
    GetSmartLinkRequest *req = (GetSmartLinkRequest *)(sender());
    SeafileLinkDialog *dialog = new SeafileLinkDialog(smart_link, protocol_link, NULL);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    req->deleteLater();
}

void SeafileExtensionHandler::onGetSmartLinkFailed(const ApiError& error)
{
    QString error_msg = translateHttpErrorCode(error, "internal link");
    seafApplet->warningBox(tr("Failed to get internal link: %1").arg(error_msg));
}

void SeafileExtensionHandler::lockFile(const QString& repo_id,
                                       const QString& path_in_repo,
                                       bool lock)
{
    // qDebug("path_in_repo: %s", path_in_repo.toUtf8().data());
    const Account account = seafApplet->accountManager()->getAccountByRepo(repo_id);
    if (!account.isValid()) {
        return;
    }

    LockFileRequest *req = new LockFileRequest(
        account, repo_id, path_in_repo, lock);

    connect(req, SIGNAL(success(const QString&)),
            this, SLOT(onLockFileSuccess()));
    connect(req, SIGNAL(failed(const ApiError&)),
            this, SLOT(onLockFileFailed(const ApiError&)));

    req->send();
}

void SeafileExtensionHandler::privateShare(const QString& repo_id,
                                           const QString& path_in_repo,
                                           bool to_group)
{
    const Account account = seafApplet->accountManager()->getAccountByRepo(repo_id);
    if (!account.isValid()) {
        qWarning("no account found for repo %12s", repo_id.toUtf8().data());
        return;
    }

    LocalRepo repo;
    seafApplet->rpcClient()->getLocalRepo(repo_id, &repo);
    PrivateShareDialog *dialog = new PrivateShareDialog(account, repo_id, repo.name,
                                                        path_in_repo, to_group,
                                                        NULL);

    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void SeafileExtensionHandler::openUrlWithAutoLogin(const QUrl& url)
{
    AutoLoginService::instance()->startAutoLogin(url.toString());
}

void SeafileExtensionHandler::onShareLinkGenerated(const QString& link)
{
    GetSharedLinkRequest *req = qobject_cast<GetSharedLinkRequest *>(sender());
    const QString repo_id = req->getRepoId();
    const QString repo_path = req->getRepoPath();

    SharedLinkDialog *dialog = new SharedLinkDialog(link,
                                                    repo_id,
                                                    repo_path,
                                                    NULL);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void SeafileExtensionHandler::onGetSharedLinkFailed(const ApiError& error) {
    QString error_msg = translateHttpErrorCode(error, "shared link");
    seafApplet->warningBox(tr("failed to get share link: %1").arg(error_msg));
}

void SeafileExtensionHandler::onLockFileSuccess()
{
    LockFileRequest *req = qobject_cast<LockFileRequest *>(sender());
    LocalRepo repo;
    seafApplet->rpcClient()->getLocalRepo(req->repoId(), &repo);
    if (repo.isValid()) {
        seafApplet->rpcClient()->markFileLockState(req->repoId(), req->path(), req->lock());
        QString path = QDir::toNativeSeparators(QDir(repo.worktree).absoluteFilePath(req->path().mid(1)));
        SHChangeNotify(SHCNE_ATTRIBUTES, SHCNF_PATH, path.toUtf8().data(), NULL);
    }
}

void SeafileExtensionHandler::onLockFileFailed(const ApiError& error)
{
    LockFileRequest *req = qobject_cast<LockFileRequest *>(sender());
    QString str = req->lock() ? tr("Failed to lock file") : tr("Failed to unlock file");
    seafApplet->warningBox(QString("%1: %2").arg(str, error.toString()));
}

void SeafileExtensionHandler::getUploadLink(const QString& repo_id, const QString& path_in_repo)
{
    const Account account =
            seafApplet->accountManager()->getAccountByRepo(repo_id);
    if (!account.isValid()) {
        return;
    }

    GetUploadLinkRequest *req = new GetUploadLinkRequest(
            account, repo_id, "/" + path_in_repo);
    connect(req, SIGNAL(success(const QString&)), this,
            SLOT(onGetUploadLinkSuccess(const QString)));
    connect(req, SIGNAL(failed(const ApiError&)), this,
            SLOT(onGetUploadLinkFailed(const ApiError&)));
    req->send();

}

void SeafileExtensionHandler::onGetUploadLinkSuccess(const QString& upload_link)
{
    UploadLinkDialog *dialog = new UploadLinkDialog(upload_link, NULL);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void SeafileExtensionHandler::onGetUploadLinkFailed(const ApiError& error)
{
    GetUploadLinkRequest *req = qobject_cast<GetUploadLinkRequest *>(sender());
    QString error_msg = translateHttpErrorCode(error, "upload link");
    seafApplet->messageBox(tr("Failed to get upload link: %1").arg(error_msg));
    req->deleteLater();
}

void SeafileExtensionHandler::showLockedBy(const QString& repo_id, const QString& path_in_repo)
{
    // qWarning("SeafileExtensionHandler::showLockedBy is called for %s %s\n",
    //          toCStr(repo_id),
    //          toCStr(path_in_repo));
    const Account account =
        seafApplet->accountManager()->getAccountByRepo(repo_id);
    if (!account.isValid()) {
        return;
    }

    GetFileLockInfoRequest *req = new GetFileLockInfoRequest(
        account, repo_id, QString("/").append(path_in_repo));

    connect(req, SIGNAL(success(bool, const QString&)), this,
            SLOT(onGetFileLockInfoSuccess(bool, const QString &)));

    connect(req, SIGNAL(failed(const ApiError&)),
            this, SLOT(onGetFileLockInfoFailed(const ApiError&)));

    req->send();
}

void SeafileExtensionHandler::onGetFileLockInfoSuccess(bool found, const QString& lock_owner)
{
    // printf ("found: %s, lock_owner: %s\n", found ? "true" : "false", toCStr(lock_owner));
    GetFileLockInfoRequest *req = qobject_cast<GetFileLockInfoRequest *>(sender());
    const QString file = ::getBaseName(req->path());

    if (found) {
        seafApplet->messageBox(tr("File \"%1\" is locked by %2").arg(file, lock_owner));
    } else {
        seafApplet->messageBox(tr("Failed to get lock information for file \"%1\"").arg(file));
    }
    req->deleteLater();
}

void SeafileExtensionHandler::onGetFileLockInfoFailed(const ApiError& error)
{
    GetFileLockInfoRequest *req = qobject_cast<GetFileLockInfoRequest *>(sender());
    const QString file = ::getBaseName(req->path());
    seafApplet->messageBox(tr("Failed to get lock information for file \"%1\"").arg(file));
    req->deleteLater();
}



void ExtConnectionListenerThread::run()
{
    std::string local_pipe_name = utils::win::getLocalPipeName(kSeafExtPipeName);
    qWarning("[ext listener] listening on %s", local_pipe_name.c_str());
    while (1) {
        HANDLE pipe = INVALID_HANDLE_VALUE;
        bool connected = false;

        pipe = CreateNamedPipe(
            local_pipe_name.c_str(),  // pipe name
            PIPE_ACCESS_DUPLEX,       // read/write access
            PIPE_TYPE_MESSAGE |       // message type pipe
            PIPE_READMODE_MESSAGE |   // message-read mode
            PIPE_WAIT,                // blocking mode
            PIPE_UNLIMITED_INSTANCES, // max. instances
            kPipeBufSize,             // output buffer size
            kPipeBufSize,             // input buffer size
            0,                        // client time-out
            NULL);                    // default security attribute

        if (pipe == INVALID_HANDLE_VALUE) {
            qWarning ("Failed to create named pipe, GLE=%lu\n",
                      GetLastError());
            return;
        }

        /* listening on this pipe */
        connected = ConnectNamedPipe(pipe, NULL) ?
            true : (GetLastError() == ERROR_PIPE_CONNECTED);

        if (!connected) {
            qWarning ("Failed on ConnectNamedPipe(), GLE=%lu\n",
                      GetLastError());
            CloseHandle(pipe);
            return;
        }

        qDebug ("[ext pipe] Accepted an extension pipe client\n");
        servePipeInNewThread(pipe);
    }
}

void ExtConnectionListenerThread::servePipeInNewThread(HANDLE pipe)
{
    ExtCommandsHandler *t = new ExtCommandsHandler(pipe);

    connect(t, SIGNAL(generateShareLink(const QString&, const QString&, bool, bool)),
            this, SIGNAL(generateShareLink(const QString&, const QString&, bool, bool)));
    connect(t, SIGNAL(lockFile(const QString&, const QString&, bool)),
            this, SIGNAL(lockFile(const QString&, const QString&, bool)));
    connect(t, SIGNAL(privateShare(const QString&, const QString&, bool)),
            this, SIGNAL(privateShare(const QString&, const QString&, bool)));
    connect(t, SIGNAL(openUrlWithAutoLogin(const QUrl&)),
            this, SIGNAL(openUrlWithAutoLogin(const QUrl&)));
    connect(t, SIGNAL(showLockedBy(const QString&, const QString&)),
            this, SIGNAL(showLockedBy(const QString&, const QString&)));
    connect(t, SIGNAL(getUploadLink(const QString&, const QString&)),
            this, SIGNAL(getUploadLink(const QString&, const QString&)));
    t->start();
}

ExtCommandsHandler::ExtCommandsHandler(HANDLE pipe)
{
    pipe_ = pipe;
}

void ExtCommandsHandler::run()
{
    while (1) {
        QStringList args;
        if (!readRequest(&args)) {
            qWarning ("failed to read request from shell extension: %s",
                      formatErrorMessage().c_str());
            break;
        }

        QString cmd = args.takeAt(0);
        QString resp;
        if (cmd == "list-repos") {
            resp = handleListRepos(args);
        } else if (cmd == "get-share-link") {
            handleGenShareLink(args, false);
        } else if (cmd == "get-internal-link") {
            handleGenShareLink(args, true);
        } else if (cmd == "get-file-status") {
            resp = handleGetFileStatus(args);
        } else if (cmd == "lock-file") {
            handleLockFile(args, true);
        } else if (cmd == "unlock-file") {
            handleLockFile(args, false);
        } else if (cmd == "private-share-to-group") {
            handlePrivateShare(args, true);
        } else if (cmd == "private-share-to-user") {
            handlePrivateShare(args, false);
        } else if (cmd == "show-history") {
            handleShowHistory(args);
        } else if (cmd == "show-locked-by") {
            handleShowLockedBy(args);
        } else if (cmd == "get-upload-link") {
            handleGetUploadLink(args);
        } else {
            qWarning ("[ext] unknown request command: %s", cmd.toUtf8().data());
        }

        if (!sendResponse(resp)) {
            qWarning ("failed to write response to shell extension: %s",
                      formatErrorMessage().c_str());
            break;
        }
    }

    qDebug ("An extension client is disconnected: GLE=%lu\n",
            GetLastError());
    DisconnectNamedPipe(pipe_);
    CloseHandle(pipe_);
}

bool ExtCommandsHandler::readRequest(QStringList *args)
{
    uint32_t len = 0;
    if (!extPipeReadN(pipe_, &len, sizeof(len)) || len == 0)
        return false;

    QScopedArrayPointer<char> buf(new char[len + 1]);
    buf.data()[len] = 0;
    if (!extPipeReadN(pipe_, buf.data(), len))
        return false;

    QStringList list = QString::fromUtf8(buf.data()).split('\t');
    if (list.empty()) {
        qWarning("[ext] got an empty request");
        return false;
    }
    *args = list;
    return true;
}

bool ExtCommandsHandler::sendResponse(const QString& resp)
{
    QByteArray raw_resp = resp.toUtf8();
    uint32_t len = raw_resp.length();

    if (!extPipeWriteN(pipe_, &len, sizeof(len))) {
        return false;
    }
    if (len > 0) {
        if (!extPipeWriteN(pipe_, raw_resp.data(), len)) {
            return false;
        }
    }
    return true;
}

QList<LocalRepo> ExtCommandsHandler::listLocalRepos(quint64 ts)
{
    return ReposInfoCache::instance()->getReposInfo(ts);
}

void ExtCommandsHandler::handleGenShareLink(const QStringList& args, bool internal)
{
    if (args.size() != 1) {
        return;
    }
    QString path = normalizedPath(args[0]);
    foreach (const LocalRepo& repo, listLocalRepos()) {
        QString wt = normalizedPath(repo.worktree);
        // qDebug("path: %s, repo: %s", path.toUtf8().data(), wt.toUtf8().data());
        if (path.length() > wt.length() && path.startsWith(wt) && path.at(wt.length()) == '/') {
            QString path_in_repo = path.mid(wt.size());
            bool is_file = QFileInfo(path).isFile();
            emit generateShareLink(repo.id, path_in_repo, is_file, internal);
            break;
        }
    }
}

QString ExtCommandsHandler::handleListRepos(const QStringList& args)
{
    if (args.size() < 1) {
        return "";
    }
    bool ok;
    quint64 ts = args[0].toULongLong(&ok);
    if (!ok) {
        return "";
    }

    // In older versions of the shell ext it sends one argument (the
    // cache timestamp) and expects to see exactly six fields.
    bool new_version = args.size() > 1;
    QStringList infos;
    // TODO: We should use json for the requests/responses between
    // shell-ext <=> seafile client
    foreach (const LocalRepo& repo, listLocalRepos(ts)) {
        QStringList fields;
        QString file_lock = repo.account.isAtLeastProVersion(4, 3, 0)
                                ? "file-lock-supported"
                                : "file-lock-unsupported";
        QString private_share = "private-share-supported";
        if (!repo.account.isPro()) {
            private_share = "private-share-unsupported";
        } else {
            // TODO: Sometimes we can't get the repo info, e.g. when the
            // account the repo belongs to is not the current active account.
            ServerRepo server_repo = RepoService::instance()->getRepo(repo.id);
            if (server_repo.isValid() && server_repo.owner != repo.account.username) {
                private_share = "private-share-unsupported";
            }
        }
        fields << repo.id
               << repo.name
               << normalizedPath(repo.worktree)
               << repoStatus(repo)
               << file_lock
               << private_share;

        if (new_version) {
            QString internal_link_supported = repo.account.isAtLeastVersion(6, 3, 0)
                ? "internal-link-supported"
                : "internal-link-unsupported";

            fields << internal_link_supported;
        }
        infos << fields.join("\t");
    }

    if (args.value(1) == SelectiveOverlay::protocol) {
        // Overlay-only routes use the existing IPC framing. Native entries
        // precede them so a real worktree owns any overlapping path.
        QSet<QString> routes;
        for (const auto& root : ReposInfoCache::instance()->selectiveOverlayRoots()) {
            const QString route = SelectiveOverlay::routeId(root.path);
            if (routes.contains(route))
                continue;
            routes.insert(route);
            infos << QStringList{route, QStringLiteral("Selective sync"), root.path,
                                 QStringLiteral("normal"), QStringLiteral("file-lock-unsupported"),
                                 QStringLiteral("private-share-unsupported"),
                                 QStringLiteral("internal-link-unsupported")}.join('\t');
        }
    }
    return infos.join("\n");
}

QString ExtCommandsHandler::handleGetFileStatus(const QStringList& args)
{
    if (args.size() != 3) {
        return "";
    }

    QString repo_id = args[0];
    QString path_in_repo = args[1];
    bool isdir = args[2] == "true";
    if (repo_id.startsWith(SelectiveOverlay::idPrefix)) {
        return SelectiveOverlay::acceptsStatusRequest(path_in_repo, isdir)
            ? ReposInfoCache::instance()->getSelectiveOverlayStatus(repo_id)
            : QStringLiteral("none");
    }
    if (repo_id.length() != 36) {
        return "";
    }

    QString status;
    if (ReposInfoCache::instance()->getRepoFileStatus(repo_id, path_in_repo, isdir, &status)) {
        // qWarning("status for %s is %s", path_in_repo.toUtf8().data(), status.toUtf8().data());
        return status;
    }

    qWarning("failed to get file status for %s", path_in_repo.toUtf8().data());
    return "";
}

void ExtCommandsHandler::handleLockFile(const QStringList& args, bool lock)
{
    if (args.size() != 1) {
        return;
    }
    QString path = normalizedPath(args[0]);
    foreach (const LocalRepo& repo, listLocalRepos()) {
        QString wt = normalizedPath(repo.worktree);
        if (path.length() > wt.length() && path.startsWith(wt) and path.at(wt.length()) == '/') {
            QString path_in_repo = path.mid(wt.size());
            emit lockFile(repo.id, path_in_repo, lock);
            break;
        }
    }
}

void ExtCommandsHandler::handlePrivateShare(const QStringList& args,
                                            bool to_group)
{
    if (args.size() != 1) {
        return;
    }
    QString path = normalizedPath(args[0]);
    if (!QFileInfo(path).isDir()) {
        qWarning("attempted to share %s, which is not a folder",
                 path.toUtf8().data());
        return;
    }
    foreach (const LocalRepo& repo, listLocalRepos()) {
        QString wt = normalizedPath(repo.worktree);
        if (path.length() > wt.length() && path.startsWith(wt) &&
            path.at(wt.length()) == '/') {
            QString path_in_repo = path.mid(wt.size());
            emit privateShare(repo.id, path_in_repo, to_group);
            break;
        }
    }
}

void ExtCommandsHandler::handleShowHistory(const QStringList& args)
{
    if (args.size() != 1) {
        return;
    }
    QString path = normalizedPath(args[0]);
    if (QFileInfo(path).isDir()) {
        qWarning("attempted to view history of %s, which is not a regular file",
                 path.toUtf8().data());
        return;
    }
    foreach (const LocalRepo& repo, listLocalRepos()) {
        QString wt = normalizedPath(repo.worktree);
        if (path.length() > wt.length() && path.startsWith(wt) &&
            path.at(wt.length()) == '/') {
            if (repo.account.isValid()) {
                QString path_in_repo = path.mid(wt.size());
                QUrl url = "/repo/file_revisions/" + repo.id + "/";
                url = ::includeQueryParams(url, {{"p", path_in_repo}});
                emit openUrlWithAutoLogin(url);
            }
            break;
        }
    }
}


void ExtCommandsHandler::handleShowLockedBy(const QStringList& args)
{
    if (args.size() != 1) {
        return;
    }
    QString path = normalizedPath(args[0]);
    foreach (const LocalRepo& repo, listLocalRepos()) {
        QString wt = normalizedPath(repo.worktree);
        // qDebug("path: %s, repo: %s", path.toUtf8().data(), wt.toUtf8().data());
        if (path.length() > wt.length() && path.startsWith(wt) && path.at(wt.length()) == '/') {
            QString path_in_repo = path.mid(wt.size());
            emit showLockedBy(repo.id, path_in_repo);
            break;
        }
    }
}

void ExtCommandsHandler::handleGetUploadLink(const QStringList& args)
{
    if (args.size() != 1) {
        return;
    }
    QString path = normalizedPath(args[0]);
    foreach (const LocalRepo& repo, listLocalRepos()) {
        QString wt = normalizedPath(repo.worktree);
        // qDebug("path: %s, repo: %s", path.toUtf8().data(), wt.toUtf8().data());
        if (path.length() > wt.length() && path.startsWith(wt) && path.at(wt.length()) == '/') {
            QString path_in_repo = path.mid(wt.size());
            emit getUploadLink(repo.id, path_in_repo);
            break;
        }
    }
}

SINGLETON_IMPL(ReposInfoCache)

ReposInfoCache::ReposInfoCache(QObject * parent)
    : QObject(parent)
{
    cache_ts_ = 0;
    rpc_client_ = new SeafileRpcClient();
    connect(seafApplet->daemonManager(), SIGNAL(daemonRestarted()), this, SLOT(onDaemonRestarted()));
}

void ReposInfoCache::start()
{
    rpc_client_->tryConnectDaemon();
}

void ReposInfoCache::onDaemonRestarted()
{
    QMutexLocker lock(&rpc_client_mutex_);
    qDebug("reviving message poller when daemon is restarted");
    if (rpc_client_) {
        delete rpc_client_;
    }
    rpc_client_ = new SeafileRpcClient();
    rpc_client_->tryConnectDaemon();
    cache_ts_ = 0;
    cached_info_.clear();
}


QList<LocalRepo> ReposInfoCache::getReposInfo(quint64 ts)
{
    QMutexLocker lock(&rpc_client_mutex_);

    // There are two levels of repos lists cache in the shell extension:
    // 1. The extension would cache the repos list in explorer side so it
    //    doesn't need to queries the applet repeatly in situations like
    //    entering a folder with lots of files
    // 2. The applet would also cache the repos list (in ReposInfoCache), this
    //    is to reduce the overhead when different extension connections askes
    //    for the repos list simultaneously

    quint64 now = QDateTime::currentMSecsSinceEpoch();

    if (cache_ts_ != 0 && cache_ts_ > ts && now - cache_ts_ < kReposInfoCacheMSecs) {
        // qDebug("ReposInfoCache: return cached info");
        return cached_info_;
    }
    // qDebug("ReposInfoCache: fetch from daemon");

    std::vector<LocalRepo> repos;
    rpc_client_->listLocalRepos(&repos);

    for (size_t i = 0; i < repos.size(); i++) {
        LocalRepo& repo = repos[i];
        rpc_client_->getSyncStatus(repo);
    }

    cached_info_ = QVector<LocalRepo>(repos.begin(), repos.end()).toList();
    cache_ts_ = QDateTime::currentMSecsSinceEpoch();

    return cached_info_;
}

bool ReposInfoCache::getRepoFileStatus(const QString& repo_id,
                                       const QString& path_in_repo,
                                       bool isdir,
                                       QString *status)
{
    QMutexLocker lock(&rpc_client_mutex_);
    return rpc_client_->getRepoFileStatus(repo_id, path_in_repo, isdir, status) == 0;
}

QMap<QString, SelectiveOverlay::Root> ReposInfoCache::selectiveOverlayRoots()
{
    QMutexLocker lock(&selective_overlay_mutex_);
    return selective_roots_;
}

QSet<QString> ReposInfoCache::setSelectiveOverlayRoots(const QMap<QString, SelectiveOverlay::Root>& roots)
{
    QMutexLocker lock(&selective_overlay_mutex_);
    QSet<QString> changed;
    for (const auto& root : selective_roots_) {
        if (!(roots.value(root.id) == root))
            changed.insert(root.path);
    }
    for (const auto& root : roots) {
        if (!(selective_roots_.value(root.id) == root))
            changed.insert(root.path);
    }
    selective_roots_ = roots;
    roots_by_repo_.clear();
    roots_by_route_.clear();
    for (const auto& root : roots) {
        roots_by_route_[SelectiveOverlay::routeId(root.path)].append(root);
        roots_by_repo_[root.parentId].insert(root.path);
        for (auto it = root.children.cbegin(); it != root.children.cend(); ++it)
            roots_by_repo_[it.key()].insert(root.path);
    }
    return changed;
}

QSet<QString> ReposInfoCache::setSelectiveOfflineAccounts(const QSet<QString>& accounts)
{
    QMutexLocker lock(&selective_overlay_mutex_);
    QSet<QString> changed;
    for (const auto& root : selective_roots_) {
        if (offline_accounts_.contains(root.account) != accounts.contains(root.account))
            changed.insert(root.path);
    }
    offline_accounts_ = accounts;
    return changed;
}

QSet<QString> ReposInfoCache::selectiveOverlayPaths(const QString& repoId)
{
    QMutexLocker lock(&selective_overlay_mutex_);
    if (!repoId.isEmpty())
        return roots_by_repo_.value(repoId);
    QSet<QString> paths;
    for (const auto& root : selective_roots_)
        paths.insert(root.path);
    return paths;
}

QString ReposInfoCache::getSelectiveOverlayStatus(const QString& id)
{
    using namespace SelectiveOverlay;
    QList<Root> candidates;
    {
        QMutexLocker lock(&selective_overlay_mutex_);
        candidates = roots_by_route_.value(id);
    }
    if (candidates.isEmpty())
        return ipcStatus(Status::Disconnected);

    Status status = Status::Disconnected;
    Root active;
    QStringList activeWorktrees;
    {
        QMutexLocker lock(&rpc_client_mutex_);
        std::vector<CloneTask> tasks;
        if (!rpc_client_->isConnected() || rpc_client_->getCloneTasks(&tasks, false) < 0)
            return ipcStatus(Status::Disconnected);

        // A destination can be remembered by several disconnected libraries.
        // Resolve its current owner from native jobs before reporting status.
        for (const auto& root : candidates) {
            Status current;
            QStringList worktrees;
            if (!readSelectiveJobs(rpc_client_, root, tasks, &current, &worktrees))
                return ipcStatus(Status::Disconnected);
            if (current == Status::Disconnected)
                continue;
            if (status != Status::Disconnected)
                return ipcStatus(Status::Disconnected);
            status = current;
            active = root;
            activeWorktrees = worktrees;
        }
        if (status != Status::Disconnected && status < Status::Syncing) {
            const int autoSync = rpc_client_->readOverlayAutoSync();
            if (autoSync < 0)
                return ipcStatus(Status::Disconnected);
            if (!autoSync)
                status = Status::Paused;
        }
    }

    if (status == Status::Disconnected)
        return ipcStatus(status);
    // A removable worktree may be slow to stat. Release the RPC and metadata
    // locks before checking the requested root and its registered child paths.
    if (status < Status::Offline) {
        activeWorktrees.append(active.path);
        for (const auto& path : activeWorktrees) {
            if (!QFileInfo(path).isDir()) {
                status = Status::Offline;
                break;
            }
        }
    }
    QMutexLocker lock(&selective_overlay_mutex_);
    if (roots_by_route_.value(id) != candidates)
        return ipcStatus(Status::Disconnected);
    return ipcStatus(applyAvailability(status, !offline_accounts_.contains(active.account)));
}
