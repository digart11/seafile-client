#pragma once
#include <algorithm>
#include "graphite-issues.h"
#include "graphite-pending.h"
#include "configurator.h"
#include "settings-mgr.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include "sync-errors-dialog.h"
#include "sync-error-service.h"
#include "account-scope.h"
#include "account-mgr.h"
#include "api/api-error.h"
#include "connection-state.h"
#include "filebrowser/file-browser-requests.h"
#include "filebrowser/seaf-dirent.h"
#include "rpc/clone-task.h"
#include "rpc/rpc-client.h"
#include "seafile-applet.h"
#include "sync-paths.h"

namespace GraphiteIssues {

inline QString recoveryFolder(const QString& repoId)
{
    const auto data = QDir::fromNativeSeparators(seafApplet->configurator()->seafileDir());
    if (!QDir::isAbsolutePath(data) || QUuid(repoId).isNull()) return {};
    return QDir(data).filePath("recovery/" + repoId);
}

inline bool failed(const LocalRepo& r) {
    return r.worktree_invalid || r.sync_state==LocalRepo::SYNC_STATE_ERROR;
}

inline Snapshot loadLive(SyncErrorsDialog *history,const QList<SyncError> &session) {
    Snapshot out;
    auto *rpc=seafApplet->rpcClient();
    const bool connected=rpc->isConnected();
    if (connected && history) history->updateErrors();
    const bool available=connected && history && history->issuesAvailable();
    const auto account=seafApplet->accountManager()->currentAccount();
    const auto phase=ConnectionState::instance()->state(account);
    const auto now=QDateTime::currentSecsSinceEpoch();
    QList<Item> queue, reports, pending;
    QHash<QString,QString> roots;
    QSet<QString> settled, awaiting;
    bool pendingComplete = true;
    QHash<QString,QString> names,states;
    QHash<QString,int> taskReports;
    auto current=[now](int code,const QString& id,const QString& name) {
        Item item=reported(code,name,{},id,-1,now);
        item.history=false;
        item.state=tr("Active issue");
        return item;
    };
    if(!connected || phase==ConnectionState::Offline || phase==ConnectionState::AuthenticationRequired) {
        Item problem=current(phase==ConnectionState::AuthenticationRequired?SYNC_ERROR_ID_STOPPED_BY_LOGOUT:SYNC_ERROR_ID_CONNECT,{},{});
        problem.host=account.serverUrl.host();
        if(!connected) {
            problem.code=-1;
            problem.why=tr("The local synchronization service is unavailable. Live file status cannot be checked.");
            problem.next=tr("Check that Seafile is running and refresh once the service reconnects.");
        }
        out.items<<problem;
    }
    std::vector<LocalRepo> repos;
    std::vector<CloneTask> tasks;
    out.reposChecked=connected && rpc->listLocalRepos(&repos,false)==0;
    out.clonesChecked=connected && rpc->getCloneTasks(&tasks,false)==0;
    if(out.reposChecked) for(auto &r:repos) {
        names.insert(r.id,safeLabel(r.name));
        const Library repo{r.id, names.value(r.id), QDir::fromNativeSeparators(r.worktree)};
        if (!r.worktree_invalid && QDir::isAbsolutePath(repo.root)) {
            roots.insert(r.id,repo.root);
            out.roots << repo;
            rpc->getSyncStatus(r);
        }
        QJsonArray rows;
        const auto recovery = recoveryFolder(r.id);
        bool known = rpc->getPendingUpdates(r.id, &rows);
        for (const auto& value : rows) {
            Item item;
            if (!pendingItem(repo, value.toObject(), recovery, item)) { known = false; continue; }
            pending << item;
        }
        if (!known) {
            pendingComplete = false;
            out.failures.insert(r.id);
            Item item = current(-1,r.id,r.name);
            item.kind = tr("Pending updates unavailable");
            item.why = tr("The local service could not confirm all outstanding replacements.");
            item.next = tr("Refresh once the service is available. Keep your recovery copies.");
            out.items << item;
        }
        if (!rows.isEmpty()) {
            out.failures.insert(r.id);
            awaiting.insert(r.id);
        }
        if (known && rows.isEmpty() && !r.worktree_invalid && r.sync_state == LocalRepo::SYNC_STATE_DONE &&
            !taskReport(r.sync_error_code)) settled.insert(r.id);
        if (!rows.isEmpty()) states[r.id] = tr("Incoming update pending");
        else if (!known) states[r.id] = tr("Status unavailable");
        else if(r.worktree_invalid) states[r.id]=tr("Folder unavailable");
        else if(r.sync_state==LocalRepo::SYNC_STATE_ERROR) states[r.id]=tr("Sync failed");
        else if(r.sync_state==LocalRepo::SYNC_STATE_DONE) states[r.id]=tr("Last task finished");
        else states[r.id]=r.sync_state_str;
        if(!failed(r) && taskReport(r.sync_error_code)) {
            taskReports[r.id]=r.sync_error_code;
            out.failures.insert(r.id);
            if(r.sync_state==LocalRepo::SYNC_STATE_DONE)states[r.id]=tr("Task finished with a file report");
        }
        if (known && !rows.isEmpty() && !r.worktree_invalid && r.sync_error_code == SYNC_ERROR_ID_CHECKOUT_FILE)
            continue; // Each path is already listed with its own recovery actions.
        if(failed(r)){
            Item item=current(r.sync_error_code,r.id,r.name);
            if (r.worktree_invalid) {
                item.code=-1;
                item.kind=tr("Folder inaccessible");
                item.why=tr("Seafile cannot access the local synchronization folder.");
                item.next=tr("Reconnect the drive or check the folder location and permissions. Keep unsent edits backed up.");
            }
            out.failures.insert(r.id);
            out.items<<item;
        } else if (r.sync_state==LocalRepo::SYNC_STATE_UNKNOWN) {
            Item item=current(-1,r.id,r.name);
            item.kind=tr("Status unavailable");
            item.why=tr("The client could not confirm the current library state.");
            item.next=tr("Refresh after the local service reconnects.");
            out.items<<item;
            out.failures.insert(r.id);
        } else if (r.sync_state==LocalRepo::SYNC_STATE_WAITING || r.sync_state==LocalRepo::SYNC_STATE_INIT ||
                   r.sync_state==LocalRepo::SYNC_STATE_ING) {
            Item item=current(-1,r.id,r.name);
            item.pending=true;
            item.kind=r.sync_state==LocalRepo::SYNC_STATE_ING ? tr("Transfer in progress") : tr("Waiting for sync");
            item.why=r.sync_state_str;
            item.next=tr("Check the transfer status in the tray. Waiting alone does not indicate a failure.");
            queue<<item;
        }
    }
    if(out.clonesChecked) for(const auto &task:tasks) {
        if(!task.isDisplayable()) continue;
        Item item=current(task.state=="error"?task.error_code:-1,task.repo_id,task.repo_name);
        if(task.state=="error") {
            out.cloneFailure=true;
            item.state=tr("Download failed · observed");
            out.items<<item;
        } else {
            item.pending=out.clonePending=true;
            item.kind=tr("Transfer pending");
            item.why=tr("The initial library download is queued or still in progress.");
            item.next=tr("Open Advanced synchronization to check the download before taking any action.");
            queue<<item;
        }
    }
    auto append=[&](const SyncError& entry,bool receipt) {
        if(entry.error_id==SYNC_ERROR_ID_NO_ERROR)return;
        Item item=reported(entry.error_id,entry.repo_name,entry.path,entry.repo_id,entry.id,entry.timestamp);
        if(item.library.isEmpty())item.library=names.value(item.repoId);
        if(!entry.server.trimmed().isEmpty()){
            item.reportedServer=QUrl(entry.server,QUrl::StrictMode).adjusted(
                QUrl::RemoveUserInfo|QUrl::RemoveQuery|QUrl::RemoveFragment);
            item.host=item.reportedServer.host();
            if(!item.reportedServer.isValid() || item.host.isEmpty())item.repoId.clear();
        }
        if (!item.path.isEmpty() && entry.path.contains("://"))
            item.pathSource = QUrl(entry.path, QUrl::StrictMode).adjusted(
                QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
        if(receipt) {
            for(const Item &old:reports)
                if(old.repoId==item.repoId && old.path==item.path && old.code==item.code &&
                   qAbs(old.time-item.time)<=120) return;
            item.state=tr("Received · resolution unknown");
        }
        reports<<item;
    };
    if(history) for(const auto &entry:history->recordedIssues()) append(entry,false);
    for(const auto &entry:session) append(entry,true);
    for(auto it=names.constBegin();it!=names.constEnd();++it) {
        for(int code:{LastSyncError::instance()->getRepoSyncError(it.key()),taskReports.value(it.key(),-1)}){
            if(!taskReport(code))continue;
            bool listed=false;
            for(const auto &item:reports) if(item.repoId==it.key() && item.code==code)listed=true;
            if(!listed && !(code==SYNC_ERROR_ID_CHECKOUT_FILE && awaiting.contains(it.key())))
                reports<<reported(code,it.value(),{},it.key(),-1,0);
        }
    }
    for(auto &item:reports) {
        const auto state=states.value(item.repoId);
        if(!state.isEmpty())item.libraryState=state;
        if (item.path.isEmpty() || !roots.contains(item.repoId)) continue;
        item.fullPath = QDir(roots.value(item.repoId)).filePath(item.path);
        const bool replacement = item.code == SYNC_ERROR_ID_CHECKOUT_FILE ||
                                 item.code == SYNC_ERROR_ID_FILE_LOCKED_BY_APP;
        if (replacement) {
            item.recoveryDir = recoveryFolder(item.repoId);
            // A cleared checkout is distinguishable from an unreconciled conflict.
            // Also verify the path, since the last library task alone cannot prove this.
            if (settled.contains(item.repoId) && !item.reportedServer.isEmpty() && item.pathSource.isEmpty()) {
                QString status;
                if (rpc->getRepoFileStatus(item.repoId, item.path, false, &status) == 0 &&
                    status == "synced" && QFileInfo(item.fullPath).isFile()) {
                    item.cleared = true;
                    item.state = tr("Historical - checkout cleared");
                    item.next = tr("No pending checkout remains for this synced path. Review preserved versions if needed.");
                }
            }
        }
    }
    std::stable_sort(reports.begin(),reports.end(),[](const Item &a,const Item &b){return a.time>b.time;});
    out.items = pending + out.items;
    out.note=tr("This device · All accounts    %1 current issues    %2 earlier reports    %3 waiting or active")
        .arg(out.items.size()).arg(reports.size()).arg(queue.size());
    if(!pendingComplete || !available || !out.reposChecked || !out.clonesChecked)
        out.note+=tr("\nPartial snapshot. History may be out of date. Refresh once the service reconnects.");
    out.items.append(reports);
    out.items.append(queue);
    return out;
}

inline QUrl origin(QUrl address) {
    address=address.adjusted(QUrl::StripTrailingSlash|QUrl::RemoveUserInfo|QUrl::RemoveQuery|QUrl::RemoveFragment);
    if(address.port()<0)address.setPort(address.scheme()=="https"?443:80);
    if(address.path()=="/")address.setPath({});
    return address;
}

struct Binding {
    QString scope, root;
    Recovery::Location location;
    bool encrypted = false, canRetry = false, canApply = false;
};

struct LiveCheck {
    Binding binding;
    Recovery::File file;
    Recovery::Server object;
    QByteArray bytes, digest;
    bool cancelled = false, serverFile = false, ready = false;
};

inline bool verifyBinding(const Item& item, Binding& binding)
{
    auto* rpc = seafApplet->rpcClient();
    const auto account = seafApplet->accountManager()->currentAccount();
    const auto& url = account.serverUrl;
    QString address, owner;
    LocalRepo repo;
    if (!rpc->isConnected() || !account.isValid() || QUuid(item.repoId).isNull() ||
        (url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty() ||
        !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment() ||
        (!item.reportedServer.isEmpty() && origin(item.reportedServer) != origin(url)) ||
        rpc->getRepoProperty(item.repoId, "server-url", &address) < 0 ||
        origin(QUrl(address, QUrl::StrictMode)) != origin(url) ||
        rpc->getRepoProperty(item.repoId, "email", &owner) < 0 || owner.isEmpty() ||
        (owner != account.username && owner != account.accountInfo.email) ||
        rpc->getLocalRepo(item.repoId, &repo) < 0 || repo.id != item.repoId)
        return false;
    if (!item.pathSource.isEmpty()) {
        const auto source = origin(item.pathSource);
        const auto base = origin(url);
        if (source.scheme() != base.scheme() || source.host() != base.host() ||
            source.port() != base.port() || !source.path().startsWith(base.path() + '/'))
            return false;
    }
    binding.scope = AccountScope::credentials(account);
    binding.root = QDir::fromNativeSeparators(repo.worktree);
    binding.encrypted = repo.encrypted;
    if (!item.fullPath.isEmpty() && !SyncPaths::same(item.fullPath,QDir(binding.root).filePath(item.path)))
        return false;
    binding.canApply = repo.auto_sync && seafApplet->settingsManager()->autoSync() && !repo.worktree_invalid;
    if (!repo.worktree_invalid)
        binding.location = Recovery::locate(binding.root, item.path);
    // A historical path is not evidence of a live failure. Only request a
    // library retry for the same error still present on the current task.
    binding.canRetry = !item.pending && !item.cleared && !(item.history && item.code == SYNC_ERROR_ID_CHECKOUT_FILE) &&
        retryable(item.code) && !binding.location.folder.isEmpty() &&
        (item.path.isEmpty() || !binding.location.file.isEmpty()) &&
        repo.auto_sync && seafApplet->settingsManager()->autoSync() &&
        (repo.sync_state == LocalRepo::SYNC_STATE_ERROR || repo.sync_state == LocalRepo::SYNC_STATE_DONE) &&
        repo.sync_error_code == item.code;
    return true;
}

inline void refuse(Actions* panel, const QString& reason)
{
    panel->wait(reason);
    panel->finish(reason);
    panel->check->ready = false;
    panel->check->bytes.clear();
}

inline bool stillMapped(const Item& item, Actions* panel)
{
    auto& previous = panel->check->binding;
    Binding current;
    if (panel->check->cancelled || !verifyBinding(item, current) ||
        current.scope != previous.scope || current.root != previous.root ||
        current.location.folder != previous.location.folder || current.location.file != previous.location.file ||
        current.encrypted != previous.encrypted) {
        refuse(panel, tr("The account, file or library mapping changed. Refresh to check again."));
        return false;
    }
    previous.canRetry = current.canRetry;
    previous.canApply = current.canApply;
    return true;
}

inline void enableVerified(const Item& item, Actions* panel, const QString& message)
{
    const auto& check = *panel->check;
    if (check.cancelled)
        return;
    panel->finish(message);
    panel->allow("folder", !check.binding.location.folder.isEmpty());
    panel->allow("versions", !item.path.isEmpty() && !check.binding.encrypted);
    panel->allow("web", item.path.isEmpty() || check.serverFile);
    panel->allow("retry", check.binding.canRetry);
    panel->allowKeep(check.ready);
    panel->allow("resolve",item.canResolve() && check.binding.canApply && !check.binding.location.folder.isEmpty());
    panel->allow("export",!check.binding.location.folder.isEmpty());
    panel->allow("preserved",!item.recoveryDir.isEmpty() && Recovery::safeDirectory(item.recoveryDir));
}

inline QString metadata(qint64 size, qint64 modified)
{
    const auto stamp = modified > 0 ? QDateTime::fromSecsSinceEpoch(modified).toString("yyyy-MM-dd HH:mm:ss t")
                                    : tr("Time unknown");
    return (size < 0 ? tr("Size unknown") : GraphiteHistory::byteSize(size)) + " · " + stamp;
}

// The directory API supplies the current file object ID. It is neither the
// digest of a byte stream nor a commit/revision or originating device ID.
using EntryCheck = std::function<void(const Recovery::Server&, const QString&, bool)>;
inline void queryFile(const Item& item, Actions* panel, EntryCheck found)
{
    const auto account = seafApplet->accountManager()->currentAccount();
    const QString parent = "/" + item.path.left(item.path.lastIndexOf('/') + 1);
    auto* request = new GetDirentsRequest(account, item.repoId, parent);
    request->setParent(panel);
    request->setUseCache(false);
    const auto fail = [panel,request,item](const ApiError&) {
        request->deleteLater();
        if (!stillMapped(item, panel)) return;
        panel->check->serverFile = panel->check->ready = false;
        panel->server->setText(tr("Server · metadata unavailable"));
        enableVerified(item, panel, tr("Check your connection and access. Compare again before choosing a copy."));
    };
    QObject::connect(request, &GetDirentsRequest::failed, panel, fail);
    QObject::connect(request, &SeafileApiRequest::failed, panel, fail);
    QObject::connect(request, &GetDirentsRequest::success, panel,
        [panel,request,item,found,account](bool, const QList<SeafDirent>& entries, const QString& repoId) {
            request->deleteLater();
            if (!stillMapped(item, panel)) return;
            if (!request->reply() || request->reply()->url() != request->url() ||
                !AccountScope::matches(account, seafApplet->accountManager()->currentAccount()) || repoId != item.repoId) {
                refuse(panel, tr("The account or library changed. Refresh to check again."));
                return;
            }
            const QString name = item.path.section('/', -1);
            int matches = 0;
            const SeafDirent* target = nullptr;
            for (const auto& entry : entries) {
                if (!entry.name.compare(name, Qt::CaseInsensitive)) ++matches;
                if (entry.isFile() && entry.name == name) target = &entry;
            }
            if (!target) {
                panel->check->serverFile = panel->check->ready = false;
                panel->server->setText(tr("Server · no visible file at this exact path"));
                enableVerified(item, panel, tr("Check whether the file was renamed or your access changed."));
                return;
            }
            const auto& entry = *target;
            panel->check->serverFile = true;
            const auto source = safeLabel(entry.modifier_name);
            Recovery::Server object{entry.id, entry.size_reported ? qint64(entry.size) : -1,
                                    qint64(entry.mtime), entry.is_locked};
            found(object, source, matches == 1);
        });
    request->send();
}

inline void showLocal(Actions* panel)
{
    const auto& path = panel->check->binding.location.file;
    const QFileInfo info(path);
    panel->device->setText(path.isEmpty() || !info.isFile() ? tr("Local · no accessible file at this exact path") :
        tr("Local · ") + metadata(info.size(), info.lastModified().toSecsSinceEpoch()));
}

inline void compareBytes(const Item& item, Actions* panel)
{
    auto& check = *panel->check;
    const auto path = check.binding.location.file;
    auto result = std::make_shared<Recovery::File>();
    auto* worker = QThread::create([path,result] {
        QByteArray bytes;
        if (!Recovery::read(path, *result, bytes))
            *result = {};
    });
    QObject::connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    QObject::connect(worker, &QThread::finished, panel, [panel,item,result] {
        if (!stillMapped(item, panel)) return;
        auto& check = *panel->check;
        if (result->digest.isEmpty()) {
            check.bytes.clear();
            enableVerified(item, panel, tr("The local file is locked, changing or unavailable. Close the editor and compare again."));
            return;
        }
        check.file = *result;
        panel->device->setText(tr("Local · ") + metadata(result->size, result->modified / 1000));
        queryFile(item, panel, [panel,item](const Recovery::Server& latest, const QString&, bool unique) {
            auto& check = *panel->check;
            if (!unique || !check.object.matches(latest)) {
                check.bytes.clear();
                enableVerified(item, panel, tr("The server version changed during comparison. Compare again."));
                return;
            }
            check.digest = Recovery::hash(check.bytes);
            check.ready = true;
            panel->evidence(tr("Server object ID  %1\nLocal SHA-256  %2\nServer SHA-256  %3")
                .arg(check.object.objectId, QString::fromLatin1(check.file.digest.toHex()),
                     QString::fromLatin1(check.digest.toHex())));
            const auto comparison = check.file.digest == check.digest ?
                tr("Current file contents match. Other conflict copies may still differ.") :
                tr("These current files have different contents.");
            enableVerified(item, panel, comparison + " " +
                tr("Keep saves both originals and your choice outside sync. Review any other conflict copies separately."));
        });
    });
    worker->start();
}

// Fetch only an object linked to the inspected directory entry, using a
// fresh client without account credentials, cookies, redirects or TLS bypass.
inline void downloadForComparison(const Item& item, Actions* panel)
{
    const auto account = seafApplet->accountManager()->currentAccount();
    auto* link = new GetFileDownloadLinkRequest(account, item.repoId, "/" + item.path);
    link->setParent(panel);
    link->setUseCache(false);
    const auto failed = [panel,item] {
        panel->check->bytes.clear();
        panel->check->ready = false;
        if (!stillMapped(item, panel)) return;
        enableVerified(item, panel, tr("Could not verify this download. View the server version and save an independent copy."));
    };
    QObject::connect(link, &SeafileApiRequest::failed, panel, [link,failed](const ApiError&) {
        link->deleteLater();
        failed();
    });
    QObject::connect(link, &GetFileDownloadLinkRequest::success, panel,
        [panel,item,link,account,failed](const QString& raw) {
            link->deleteLater();
            if (!stillMapped(item, panel)) return;
            const QUrl url(raw, QUrl::StrictMode);
            const auto& address = account.serverUrl;
            const auto& object = panel->check->object;
            if (!link->reply() || link->reply()->url() != link->url() ||
                !object.valid() || link->fileId() != object.objectId || !url.isValid() ||
                url.scheme() != "https" || address.scheme() != "https" ||
                url.host() != address.host() || url.port(443) != address.port(443) ||
                !url.userInfo().isEmpty() || url.hasFragment()) {
                failed();
                return;
            }
            auto* manager = new QNetworkAccessManager(panel);
            QNetworkRequest request(url);
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
            request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
            request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
            request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
            request.setRawHeader("Accept-Encoding", "identity");
            request.setTransferTimeout(30000);
            auto* reply = manager->get(request);
            reply->setReadBufferSize(256 * 1024);
            const auto receive = [panel, reply] {
                auto& state = *panel->check;
                if (state.cancelled || reply->bytesAvailable() > state.object.size - state.bytes.size())
                    return false;
                state.bytes += reply->readAll();
                return state.bytes.size() <= state.object.size;
            };
            QObject::connect(reply, &QNetworkReply::readyRead, panel, [receive,reply] {
                if (!receive()) reply->abort();
            });
            QObject::connect(reply, &QNetworkReply::finished, panel, [=] {
                manager->deleteLater();
                const auto& state = *panel->check;
                if (reply->error() != QNetworkReply::NoError ||
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200 ||
                    !receive() || state.bytes.size() != state.object.size) {
                    failed();
                    return;
                }
                if (stillMapped(item, panel))
                    compareBytes(item, panel);
            });
        });
    link->send();
}

inline void compare(const Item& item, Actions* panel)
{
    auto& check = *panel->check;
    check.bytes.clear();
    check.ready = check.serverFile = false;
    panel->evidence();
    panel->wait(tr("Checking the current versions…"));
    showLocal(panel);
    panel->server->setText(tr("Server · checking…"));
    queryFile(item, panel, [panel,item](const Recovery::Server& object, const QString& author, bool unique) {
        auto& check = *panel->check;
        check.object = object;
        QString line = tr("Server · ") + metadata(object.size, object.modified);
        if (!author.isEmpty()) line += tr(" · Edited by %1").arg(author);
        if (object.locked) line += tr(" · Locked");
        if (object.identified()) {
            line += tr(" · Object %1").arg(object.objectId.left(10));
            panel->evidence(tr("Server object ID  %1").arg(object.objectId));
        }
        panel->server->setText(line);
        if (item.code != SYNC_ERROR_ID_CONFLICT) {
            if (object.locked) check.binding.canRetry = false;
            enableVerified(item, panel, object.locked ? tr("Ask the lock owner to release this file before retrying.") :
                tr("The server file is visible. This check does not verify write access or resolve the report."));
            return;
        }
        const auto& location = check.binding.location;
        if (!unique || !object.valid() || location.file.isEmpty() ||
            (item.history && item.reportedServer.isEmpty() && item.pathSource.isEmpty()) ||
            !Recovery::allowedName(item.path.section('/', -1)) ||
            QFileInfo(location.file).size() > Recovery::maxBytes ||
            seafApplet->accountManager()->currentAccount().serverUrl.scheme() != "https") {
            enableVerified(item, panel, tr("Automatic copying needs a known server, two exact readable files up to 64 MiB each "
                                           "and a verified HTTPS file ID. Save both copies independently."));
            return;
        }
        panel->wait(tr("Comparing the current file contents in memory…"));
        downloadForComparison(item, panel);
    });
}

inline QStringList activeRoots()
{
    std::vector<LocalRepo> repos;
    std::vector<CloneTask> tasks;
    auto* rpc = seafApplet->rpcClient();
    if (!rpc->isConnected() || rpc->listLocalRepos(&repos, false) != 0 || rpc->getCloneTasks(&tasks, false) != 0)
        return {};
    QStringList roots;
    for (const auto& repo : repos) roots << SyncPaths::resolved(repo.worktree);
    for (const auto& task : tasks)
        if (task.isDisplayable()) roots << SyncPaths::resolved(task.worktree);
    return roots;
}

inline void keep(const Item& item, const QString& choice, Actions* panel)
{
    auto& check = *panel->check;
    if (item.code != SYNC_ERROR_ID_CONFLICT || !check.ready || !keepAction(choice))
        return;
    QPointer<Actions> guard(panel);
    const auto parent = QFileDialog::getExistingDirectory(panel->window(),
        tr("Choose a private folder outside all sync folders"), {},
        QFileDialog::ShowDirsOnly | QFileDialog::ReadOnly | QFileDialog::DontResolveSymlinks);
    if (!guard || parent.isEmpty() || !stillMapped(item, panel))
        return;
    if (!Recovery::destinationAllowed(parent, activeRoots()) ||
        !SyncPaths::same(parent, SyncPaths::resolved(parent))) {
        enableVerified(item, panel, tr("Select a private folder on a local drive outside every sync folder. "
                                       "Linked folders and unknown library locations cannot be used."));
        return;
    }
    const QString name = Recovery::newFolderName();
    QMessageBox confirm(QMessageBox::Question, choiceName(choice), {}, QMessageBox::Save | QMessageBox::Cancel, panel->window());
    confirm.setTextFormat(Qt::PlainText);
    confirm.setText(confirmation(choice, item.name(), QDir(parent).filePath(name)));
    confirm.setDefaultButton(QMessageBox::Cancel);
    if (confirm.exec() != QMessageBox::Save || !guard || !stillMapped(item, panel))
        return;
    panel->wait(tr("Rechecking your selections before saving…"));
    check.ready = false;
    queryFile(item, panel, [panel,item,choice,parent,name](const Recovery::Server& metadata, const QString&, bool unique) {
        const auto& state = *panel->check;
        const auto roots = activeRoots();
        if (!unique || !state.object.matches(metadata) || !Recovery::destinationAllowed(parent, roots) ||
            !SyncPaths::same(parent, SyncPaths::resolved(parent))) {
            enableVerified(item, panel, tr("The server version or destination changed. Compare again before saving."));
            return;
        }
        panel->wait(tr("Preserving both originals and checking each copy…"));
        const auto root = state.binding.root;
        const auto file = state.file;
        const auto digest = state.digest;
        const auto bytes = state.bytes;
        auto result = std::make_shared<Recovery::Result>();
        auto* worker = QThread::create([=] {
            *result = Recovery::exportPair(root, item.path, file, metadata, bytes, digest,
                                           choice, roots, parent, name);
        });
        QObject::connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        QObject::connect(worker, &QThread::finished, panel, [panel,item,result] {
            if (panel->check->cancelled) return;
            panel->check->bytes.clear();
            QString message = result->complete
                ? tr("Both originals and your selection were saved. Review the result before applying it. Sync status is unchanged.")
                : result->created.isEmpty() ? tr("The local file or destination changed or is unavailable. Compare again.")
                                            : tr("Recovery is incomplete. Check the partial copies before trying again.");
            if (!result->created.isEmpty()) message += "\n" + QDir::toNativeSeparators(result->created);
            enableVerified(item, panel, message);
        });
        worker->start();
    });
}

inline bool currentReplacement(const Item& item, Actions* panel)
{
    if (!item.canResolve() || !stillMapped(item, panel)) return false;
    const auto& binding = panel->check->binding;
    QJsonArray updates;
    if (binding.canApply && !binding.location.folder.isEmpty() &&
        SyncPaths::same(item.fullPath,QDir(binding.root).filePath(item.path)) &&
        seafApplet->rpcClient()->getPendingUpdates(item.repoId,&updates)) {
        for (const auto& value : updates) {
            Item current;
            if (pendingItem({item.repoId,item.library,binding.root},value.toObject(),
                            recoveryFolder(item.repoId),current) && current.canResolve() &&
                current.path == item.path && current.fileId == item.fileId &&
                current.recoveryDir == item.recoveryDir)
                return true;
        }
    }
    refuse(panel,tr("The pending version, mapping or sync settings changed. Refresh before continuing."));
    return false;
}

inline void saveLocalCopies(const Item& item, Actions* panel)
{
    if (item.operation.isEmpty() && !item.existingCopy) return;
    QPointer<Actions> guard(panel);
    const auto parent = QFileDialog::getExistingDirectory(panel->window(),
        tr("Save readable copies in a private folder outside all sync folders"), {},
        QFileDialog::ShowDirsOnly | QFileDialog::ReadOnly | QFileDialog::DontResolveSymlinks);
    if (!guard || parent.isEmpty() || !stillMapped(item, panel)) return;
    const auto roots = activeRoots();
    if (!Recovery::destinationAllowed(parent, roots) || !SyncPaths::same(parent, SyncPaths::resolved(parent))) {
        enableVerified(item,panel,tr("Choose an unlinked folder on a local drive outside all sync folders."));
        return;
    }
    const auto root = panel->check->binding.root;
    panel->wait(tr("Copying and verifying local files..."));
    auto result = std::make_shared<Recovery::Result>();
    auto* worker = QThread::create([=] {
        *result = Recovery::exportDiskCopies(root,item.path,!item.existingCopy,roots,parent);
    });
    QObject::connect(worker,&QThread::finished,worker,&QObject::deleteLater);
    QObject::connect(worker,&QThread::finished,panel,[panel,item,result] {
        if (panel->check->cancelled) return;
        QString message = result->complete
            ? tr("Saved and verified the available local copies. The worktree is unchanged.")
            : tr("Copy incomplete. Close open files and check the destination. Private export supports up to 64 MiB per file.");
        if (!result->created.isEmpty()) message += "\n" + QDir::toNativeSeparators(result->created);
        enableVerified(item,panel,message);
    });
    worker->start();
}

inline void resolveReplacement(const Item& item, Actions* panel)
{
    if (!currentReplacement(item,panel)) return;
    const auto root = panel->check->binding.root;
    auto hashes = std::make_shared<Recovery::PendingFiles>();
    panel->wait(tr("Checking the local file and the recovery copy..."));
    auto* worker = QThread::create([=] {
        hashes->local = Recovery::pendingDigest(root,item.path);
        hashes->backup = Recovery::pendingDigest(root,item.path+".sbak");
    });
    QObject::connect(worker,&QThread::finished,worker,&QObject::deleteLater);
    QObject::connect(worker,&QThread::finished,panel,[panel,item,hashes] {
        if (!currentReplacement(item,panel)) return;
        if (!hashes->valid()) {
            enableVerified(item,panel,tr("A file is locked, linked or unreadable. Close its editor and recheck access."));
            return;
        }
        QPointer<Actions> guard(panel);
        QMessageBox confirm(QMessageBox::Question,tr("Apply the incoming version?"),{},
                            QMessageBox::Apply | QMessageBox::Cancel,panel->window());
        confirm.setTextFormat(Qt::PlainText);
        confirm.setText(tr("Replace the working file with the incoming version?\n\n%1\n\n"
                           "Seafile will save the distinct local, .sbak and incoming contents in a new folder under\n%2\n\n"
                           "These are readable copies outside library encryption. Keep this location private. "
                           "Cancel leaves the update pending.")
                        .arg(QDir::toNativeSeparators(item.fullPath),QDir::toNativeSeparators(item.recoveryDir)));
        confirm.setDetailedText(tr("Incoming file ID  %1\nLocal SHA-256  %2\nRecovery SHA-256  %3\nA dash means the file was absent.")
                                .arg(item.fileId,hashes->local,hashes->backup));
        confirm.setDefaultButton(QMessageBox::Cancel);
        if (confirm.exec()!=QMessageBox::Apply) {
            if (guard && !panel->check->cancelled) enableVerified(item,panel,tr("No recovery requested."));
            return;
        }
        if (!guard || !currentReplacement(item,panel)) return;
        const auto version = item.fileId + ":" + hashes->local + ":" + hashes->backup;
        if (!seafApplet->rpcClient()->resolvePendingUpdate(item.repoId,item.path,version)) {
            refuse(panel,tr("The service could not accept this version. Refresh and check the files before trying again."));
            return;
        }
        panel->finish(tr("Recovery requested. Keep the original files in place until the daemon finishes."));
        panel->allow("folder");
        // One local check only. Acceptance is not a successful checkout.
        QTimer::singleShot(12000,panel,[panel,item] {
            if (!stillMapped(item,panel)) return;
            QJsonArray rows;
            if (!seafApplet->rpcClient()->getPendingUpdates(item.repoId,&rows)) {
                refuse(panel,tr("Could not verify the pending queue. Refresh to check recovery."));
                return;
            }
            bool pending = false;
            for (const auto& row : rows)
                pending |= row.toObject().value("path").toString() == item.path;
            panel->allow("preserved",Recovery::safeDirectory(item.recoveryDir));
            panel->finish(pending ? tr("Still pending. Refresh to check the latest file and issue details.")
                                  : tr("The pending entry has cleared. Refresh and verify the working file and preserved copies."));
        });
    });
    worker->start();
}

inline void inspectLive(const Item& item, const QString& verb, Actions* panel)
{
    if (verb == "probe") {
        panel->check = std::make_shared<LiveCheck>();
        if (item.repoId.isEmpty()) {
            panel->allow("refresh");
            panel->finish(tr("No verified library target. Refresh after checking the connection or account."));
            return;
        }
        QObject::connect(seafApplet->accountManager(), &AccountManager::beforeAccountSwitched, panel, [panel] {
            panel->check->cancelled = true;
            panel->device->clear();
            panel->server->clear();
            refuse(panel, tr("Account changed. Refresh to verify the new account."));
        });
        panel->wait(tr("Checking the library mapping…"));
        // Avoid blocking the filter on RPCs for rows discarded during typing.
        QTimer::singleShot(90, panel, [panel,item] {
            auto& check = *panel->check;
            if (check.cancelled || !verifyBinding(item, check.binding)) {
                refuse(panel, tr("This report could not be matched to the signed-in library. Verify the account and refresh."));
                return;
            }
            QString text;
            if (!item.path.isEmpty()) showLocal(panel);
            if (check.binding.encrypted && (!item.operation.isEmpty() || item.existingCopy))
                text = tr("Recovery and export leave readable files outside the encrypted library. Use a private location.");
            else if (item.canResolve() && !check.binding.canApply)
                text = tr("Resume synchronization and check the folder before applying the incoming version.");
            else if (item.blocked && !item.canResolve() && item.operation == "update")
                text = tr("Could not verify the incoming file ID or recovery location. Keep all copies and refresh.");
            else if (check.binding.encrypted && !item.path.isEmpty())
                text = tr("Server comparison is unavailable for encrypted libraries.");
            else if (item.code == SYNC_ERROR_ID_CONFLICT && !item.path.isEmpty())
                text = tr("Compare checks the current files in memory, up to 64 MiB each. "
                          "The report does not identify the original device or revision pair.");
            else if (!item.pending && !item.cleared && retryable(item.code) && !check.binding.canRetry)
                text = tr("Retry is available only for the same current library error while synchronization is enabled.");
            enableVerified(item, panel, text);
        });
        return;
    }
    if (!panel->check || panel->busy || !stillMapped(item, panel))
        return;
    const auto& check = *panel->check;
    if (verb == "resolve") {
        resolveReplacement(item,panel);
    } else if (verb == "export") {
        saveLocalCopies(item,panel);
    } else if (verb == "preserved") {
        if (item.recoveryDir != recoveryFolder(item.repoId) || !Recovery::safeDirectory(item.recoveryDir) ||
            !QDesktopServices::openUrl(QUrl::fromLocalFile(item.recoveryDir)))
            panel->feedback->setText(tr("The recovery folder is unavailable. Refresh and check its path."));
    } else if (verb == "folder") {
        if (check.binding.location.folder.isEmpty() ||
            !QDesktopServices::openUrl(QUrl::fromLocalFile(check.binding.location.folder)))
            panel->feedback->setText(tr("The verified folder is unavailable. Refresh and check its location."));
    } else if (verb == "versions" && !item.path.isEmpty() && !check.binding.encrypted) {
        compare(item, panel);
    } else if (keepAction(verb)) {
        keep(item, verb, panel);
    } else if (verb == "web" && (item.path.isEmpty() || check.serverFile)) {
        const auto account = seafApplet->accountManager()->currentAccount();
        QUrl url = item.path.isEmpty() ? account.getAbsoluteUrl("repo/" + item.repoId)
            : account.getAbsoluteUrl("lib/" + item.repoId + "/file/" +
                QString::fromLatin1(QUrl::toPercentEncoding(item.path, "/")));
        if (!QDesktopServices::openUrl(url))
            panel->feedback->setText(tr("The browser could not open this item."));
    } else if (verb == "retry") {
        if (!check.binding.canRetry) {
            enableVerified(item, panel, tr("This task changed or is paused. Refresh to check its status."));
            return;
        }
        QPointer<Actions> guard(panel);
        if (QMessageBox::question(panel->window(), tr("Request library sync?"),
                tr("This asks Seafile to sync the entire library, including pending edits and deletions. "
                   "Save open work and check your backups before continuing."),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes ||
            !guard || !stillMapped(item, panel) || !check.binding.canRetry)
            return;
        seafApplet->rpcClient()->syncRepoImmediately(item.repoId);
        panel->allow("retry", false);
        panel->feedback->setText(tr("Library sync requested. Refresh to check progress. Completion is unconfirmed."));
    }
}
} // namespace GraphiteIssues
