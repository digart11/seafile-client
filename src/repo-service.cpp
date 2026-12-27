#if !defined(_MSC_VER)
#include <unistd.h>
#endif
#include <algorithm>
#include <memory>

#include <sqlite3.h>

#include <QTimer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QSet>
#include <QDesktopServices>
#include <QThreadPool>

#include "configurator.h"
#include "seafile-applet.h"
#include "rpc/rpc-client.h"
#include "rpc/local-repo.h"
#include "rpc/clone-task.h"
#include "account-mgr.h"
#include "api/server-repo.h"
#include "api/requests.h"
#include "ui/main-window.h"
#include "utils/utils.h"
#include "utils/file-utils.h"
#include "utils/uninstall-helpers.h"

#include "filebrowser/file-browser-manager.h"
#include "filebrowser/data-cache.h"
#include "filebrowser/data-mgr.h"

#include "repo-service.h"
#include "ui/cloud-folder.h"
#ifdef Q_OS_WIN
#include "ui/library-root-icon.h"
#endif
#include "sync-paths.h"
#include "repo-service-helper.h"
#include "open-local-helper.h"
namespace {

#ifdef Q_OS_WIN
QList<ExplorerNavigation::Library> explorerLibrariesFromRepos(const std::vector<LocalRepo>& repos)
{
    QList<ExplorerNavigation::Library> libraries;
    for (const auto& repo : repos) {
        if (repo.isValid())
            libraries.append({repo.id, repo.name, repo.worktree,
                              !repo.worktree_invalid && QFileInfo(repo.worktree).isDir()});
    }
    return libraries;
}

bool updateExplorerNavigation(const QList<ExplorerNavigation::Library>& libraries)
{
    const bool updated = ExplorerNavigation::synchronize(CloudFolder::defaultSyncParent(), libraries,
                                                         QCoreApplication::applicationFilePath());
    if (!updated)
        qWarning("Could not update Seafile File Explorer navigation registration.");
    return updated;
}
#endif

class SyncedSubfolder {
public:
    SyncedSubfolder() {}
    SyncedSubfolder(const QString &repo_id, const QString &parent_repo_id,
                    const QString &parent_path)
        : repo_id_(repo_id), parent_repo_id_(parent_repo_id),
          parent_path_(parent_path) {}
    SyncedSubfolder(const ServerRepo &repo, const ServerRepo &parent_repo,
                    const QString &parent_path)
        : repo_id_(repo.id), parent_repo_id_(parent_repo.id),
          parent_path_(parent_path) {}
    SyncedSubfolder(const SyncedSubfolder &rhs)
        : repo_id_(rhs.repo_id_), parent_repo_id_(rhs.parent_repo_id_),
          parent_path_(rhs.parent_path_) {}

    SyncedSubfolder& operator=(const SyncedSubfolder &rhs)
    {
        repo_id_ = rhs.repo_id_;
        parent_repo_id_ = rhs.parent_repo_id_;
        parent_path_ = rhs.parent_path_;
        return *this;
    }

    const QString& repoId() const { return repo_id_; }
    const QString& parentRepoId() const { return parent_repo_id_; }
    const QString& parentPath() const { return parent_path_; }

    bool isValid() const { return !repo_id_.isEmpty(); }

private:
    QString repo_id_;
    QString parent_repo_id_;
    QString parent_path_;
};

const int kRefreshReposInterval = 1000 * 60 * 5; // 5 min
const int kRetryRefreshReposInterval = 1000 * 10; // 10 seconds

bool loadSyncedFolderCB(sqlite3_stmt *stmt, void *data)
{
    std::vector<SyncedSubfolder> *synced_subfolders = static_cast<std::vector<SyncedSubfolder> *>(data);
    const char *repo_id = (const char *)sqlite3_column_text (stmt, 0);
    const char *parent_repo_id = (const char *)sqlite3_column_text (stmt, 1);
    const char *parent_path = (const char *)sqlite3_column_text (stmt, 2);
    synced_subfolders->push_back(SyncedSubfolder(repo_id, parent_repo_id, parent_path));

    return true;
}

// TODO: use lambda to replace this helper class if we are switching to C++11
template<class T>
class RepohasRepoID {
public:
    RepohasRepoID(const QString &repo_id) : repo_id_(repo_id) {}
    bool operator()(const T &repo) {
        return repo.id == repo_id_;
    }

private:
    const QString& repo_id_;
};

class SyncedSubfolderhasRepoID {
public:
    SyncedSubfolderhasRepoID(const QString &repo_id) : repo_id_(repo_id) {}
    bool operator()(const SyncedSubfolder &subfolder) {
        return subfolder.repoId() == repo_id_;
    }

private:
    const QString& repo_id_;
};

// don't rely on this,
// it is used for get repo request only
std::vector<SyncedSubfolder> synced_subfolders_;

} // namespace

SINGLETON_IMPL(RepoService)

RepoService::RepoService(QObject *parent)
    : QObject(parent), synced_subfolder_db_(NULL)
{
#ifdef Q_OS_WIN
    connect(this, &RepoService::selectiveOverlayMappingsChanged, this, [this] {
        // A child can become selective after the daemon registered its path.
        icon_mappings_dirty_ = true;
    });
#endif
    refresh_timer_ = new QTimer(this);
    connect(refresh_timer_, SIGNAL(timeout()), this, SLOT(refresh()));
    list_repo_req_ = NULL;
    in_refresh_ = false;
    wipe_in_progress_ = false;
}

RepoService::~RepoService()
{
    if (synced_subfolder_db_)
        sqlite3_close(synced_subfolder_db_);
}

void RepoService::start()
{
    ensureSyncedSubfolderDatabase();
    refresh_timer_->start(kRefreshReposInterval);


}

bool RepoService::ensureSyncedSubfolderDatabase()
{
    const char *errmsg;

    if (!synced_subfolder_db_) {
        do {
            QString db_path = QDir(seafApplet->configurator()->seafileDir()).filePath("accounts.db");
            if (sqlite3_open (db_path.toUtf8().data(), &synced_subfolder_db_)) {
                errmsg = sqlite3_errmsg (synced_subfolder_db_);
                qWarning("failed to open synced subfolder database %s: %s",
                        db_path.toUtf8().data(), errmsg ? errmsg : "no error given");

                sqlite3_close(synced_subfolder_db_);
                synced_subfolder_db_ = NULL;
                break;
            }

            // enabling foreign keys, it must be done manually from each connection
            // and this feature is only supported from sqlite 3.6.19
            const char *sql = "PRAGMA foreign_keys=ON;";
            if (sqlite_query_exec (synced_subfolder_db_, sql) < 0) {
                qWarning("sqlite version is too low to support foreign key feature\n");
                qWarning("feature synced_sub_folder is disabled\n");
                sqlite3_close(synced_subfolder_db_);
                synced_subfolder_db_ = NULL;
                break;
            }

            // create SyncedSubfolder table
            sql = "CREATE TABLE IF NOT EXISTS SyncedSubfolder ("
                "repo_id TEXT PRIMARY KEY, parent_repo_id TEXT NOT NULL, "
                "url VARCHAR(24), username VARCHAR(15), "
                "parent_path TEXT NOT NULL, "
                "FOREIGN KEY(url, username) REFERENCES Accounts(url, username) "
                "ON DELETE CASCADE ON UPDATE CASCADE );"
                "CREATE TABLE IF NOT EXISTS SelectiveSyncRoot ("
                "url TEXT NOT NULL, username TEXT NOT NULL, parent_repo_id TEXT NOT NULL, "
                "library_name TEXT NOT NULL, local_root TEXT NOT NULL, "
                "PRIMARY KEY (url, username, parent_repo_id), "
                "FOREIGN KEY(url, username) REFERENCES Accounts(url, username) "
                "ON DELETE CASCADE ON UPDATE CASCADE);";
            if (sqlite_query_exec (synced_subfolder_db_, sql) < 0) {
                qWarning("failed to create synced subfolder table\n");
                sqlite3_close(synced_subfolder_db_);
                synced_subfolder_db_ = NULL;
            }
        } while (0);
    }

    return synced_subfolder_db_ != nullptr;
}

void RepoService::stop()
{
    refresh_timer_->stop();

}

void RepoService::refreshLocalRepoList()
{
    if (seafApplet->rpcClient()->listLocalRepos(&local_repos_) < 0) {
        qWarning("unable to refresh local repos\n");
        return;
    }

#ifdef Q_OS_WIN
    auto libraries = explorerLibrariesFromRepos(local_repos_);
    addSelectiveExplorerRoots(libraries);
    updateExplorerNavigation(libraries);
    observeLocalRepos(local_repos_);
    emit localRepoSnapshotObserved(local_repos_);
#endif
}

#ifdef Q_OS_WIN
namespace {

struct SelectiveChild {
    QString parentId;
    QString root;
};

QString registeredWorktree(const LocalRepo& repo)
{
    if (repo.worktree_invalid || repo.worktree.isEmpty())
        return {};

    const QString path = QDir::fromNativeSeparators(repo.worktree);
    return QDir::isAbsolutePath(path) ? QDir::cleanPath(path) : QString();
}

} // namespace

void RepoService::observeLocalRepo(const QString& repoId, const LocalRepo& repo)
{
    const QString worktree = registeredWorktree(repo);
    if (observed_worktrees_.value(repoId) == worktree)
        return;

    auto worktrees = observed_worktrees_;
    if (worktree.isEmpty())
        worktrees.remove(repoId);
    else
        worktrees.insert(repoId, worktree);
    updateLibraryIcons(worktrees);
}

void RepoService::observeLocalRepos(const std::vector<LocalRepo>& repos)
{
    static bool checkedCloudIcon=false;
    if(!checkedCloudIcon){
        checkedCloudIcon=true;
        CloudFolder::upgradeManagedDefault();
    }
    QMap<QString, QString> worktrees;
    for (const auto& repo : repos) {
        const QString worktree = registeredWorktree(repo);
        if (repo.isValid() && !worktree.isEmpty())
            worktrees.insert(repo.id, worktree);
    }
    if (icon_mappings_dirty_ || worktrees != observed_worktrees_) {
        updateLibraryIcons(worktrees);
        return;
    }
    // No extra RPC or timer. Retry only from a complete fresh worktree snapshot.
    for (const auto& root : library_icon_retries_.keys()) {
        if (library_icon_retries_.value(root).second.hasExpired())
            applyLibraryIconWithRetry(root);
    }
}

void RepoService::applyLibraryIconWithRetry(const QString& root)
{
    if (CloudFolder::applyLibraryIcon(root)) {
        library_icon_retries_.remove(root);
        return;
    }
    if (!LibraryRootIcon::scheduleRetry(library_icon_retries_[root])) {
        library_icon_retries_.remove(root);
        qWarning("Library icon retry limit reached. The next registration or client restart will retry.");
    }
}

void RepoService::updateLibraryIcons(const QMap<QString, QString>& worktrees)
{
    if (!ensureSyncedSubfolderDatabase())
        return;

    QMap<QString, SelectiveChild> selectiveChildren;
    if (sqlite_foreach_selected_row(synced_subfolder_db_,
        "SELECT s.repo_id, s.parent_repo_id, r.local_root FROM SyncedSubfolder s "
        "LEFT JOIN SelectiveSyncRoot r ON r.url = s.url AND r.username = s.username "
        "AND r.parent_repo_id = s.parent_repo_id",
        [](sqlite3_stmt* row, void* data) {
            const auto value = [row](int column) {
                return QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(row, column)));
            };
            static_cast<QMap<QString, SelectiveChild>*>(data)->insert(value(0), {value(1), value(2)});
            return true;
        }, &selectiveChildren) < 0)
        return;

    // A remembered selective destination becomes active when its first child is registered.
    QMap<QString, bool> targets;
    for (auto it = worktrees.cbegin(); it != worktrees.cend(); ++it) {
        const auto child = selectiveChildren.constFind(it.key());
        if (child == selectiveChildren.cend()) {
            targets.insert(it.value(), true);
            continue;
        }

        // Retain the existing cleanup for previously managed child icons.
        if (!targets.contains(it.value()))
            targets.insert(it.value(), false);
        if (child->root.isEmpty() || worktrees.contains(child->parentId))
            continue;

        const QString root = QDir::cleanPath(QDir::fromNativeSeparators(child->root));
        if (QDir::isAbsolutePath(root) && SyncPaths::contains(root, it.value()) &&
            !SyncPaths::same(root, it.value()))
            targets.insert(root, true);
    }

    icon_mappings_dirty_ = false;
    QSet<QString> linked;
    for (auto it = worktrees.cbegin(); it != worktrees.cend(); ++it) {
        if (observed_worktrees_.value(it.key()) != it.value())
            linked.insert(it.value());
    }
    for (const auto& root : library_icon_retries_.keys()) {
        if (!targets.value(root) || linked.contains(root)) library_icon_retries_.remove(root);
    }
    const auto previousTargets = library_icon_targets_;
    observed_worktrees_ = worktrees;
    library_icon_targets_ = targets;
    // Subsequent status reads for the same root need no desktop.ini inspection.
    for (auto it = targets.cbegin(); it != targets.cend(); ++it) {
        const auto previous = previousTargets.constFind(it.key());
        if (!linked.contains(it.key()) && previous != previousTargets.cend() && previous.value() == it.value())
            continue;
        if (it.value())
            applyLibraryIconWithRetry(it.key());
        else
            CloudFolder::suppressLibraryIcon(it.key());
    }
}

bool RepoService::explorerLibraries(QList<ExplorerNavigation::Library>& libraries)
{
    std::vector<LocalRepo> repos;
    auto* rpc = seafApplet->rpcClient();
    if (!rpc->isConnected() || rpc->listLocalRepos(&repos, false) < 0)
        return false;
    libraries = explorerLibrariesFromRepos(repos);
    instance()->addSelectiveExplorerRoots(libraries);
    return true;
}

bool RepoService::refreshExplorerNavigation()
{
    std::vector<LocalRepo> repos;
    auto* rpc = seafApplet->rpcClient();
    if (!rpc->isConnected() || rpc->listLocalRepos(&repos, false) < 0)
        return false;

    observeLocalRepos(repos);
    emit localRepoSnapshotObserved(repos);
    auto libraries = explorerLibrariesFromRepos(repos);
    addSelectiveExplorerRoots(libraries);
    return updateExplorerNavigation(libraries);
}

QMap<QString, SelectiveOverlay::Root> RepoService::selectiveOverlayRoots()
{
    QMap<QString, SelectiveOverlay::Root> roots;
    if (!ensureSyncedSubfolderDatabase())
        return roots;

    const char* sql =
        "SELECT r.url, r.username, r.parent_repo_id, r.local_root, s.repo_id, s.parent_path "
        "FROM SelectiveSyncRoot r JOIN SyncedSubfolder s ON s.url = r.url "
        "AND s.username = r.username AND s.parent_repo_id = r.parent_repo_id";
    if (sqlite_foreach_selected_row(synced_subfolder_db_, sql, [](sqlite3_stmt* row, void* data) {
        const auto bytes = [row](int column) {
            return QByteArray(reinterpret_cast<const char*>(sqlite3_column_text(row, column)));
        };
        const QString root = SelectiveOverlay::absolutePath(QString::fromUtf8(bytes(3)));
        const QString child = SelectiveOverlay::childPath(root, QString::fromUtf8(bytes(5)));
        if (child.isEmpty() || QDir(root).isRoot() || root.contains('\t') ||
            root.contains('\r') || root.contains('\n'))
            return true;

        const QString account = SelectiveOverlay::accountKey(bytes(0), bytes(1));
        const QString parent = QString::fromUtf8(bytes(2));
        const QString id = SelectiveOverlay::rootId(account, parent, root);
        auto& group = (*static_cast<QMap<QString, SelectiveOverlay::Root>*>(data))[id];
        group.id = id;
        group.path = root;
        group.parentId = parent;
        group.account = account;
        group.children.insert(QString::fromUtf8(bytes(4)), child);
        return true;
    }, &roots) < 0)
        roots.clear();
    return roots;
}

void RepoService::addSelectiveExplorerRoots(QList<ExplorerNavigation::Library>& libraries)
{
    if (!ensureSyncedSubfolderDatabase())
        return;
    QList<ExplorerNavigation::Library> groups;
    if (sqlite_foreach_selected_row(synced_subfolder_db_,
        "SELECT r.url, r.username, r.parent_repo_id, r.library_name, r.local_root, GROUP_CONCAT(s.repo_id) "
        "FROM SelectiveSyncRoot r LEFT JOIN SyncedSubfolder s ON s.url = r.url AND s.username = r.username "
        "AND s.parent_repo_id = r.parent_repo_id GROUP BY r.url, r.username, r.parent_repo_id",
        [](sqlite3_stmt* row, void* data) {
            const auto value = [row](int i) {
                return QByteArray(reinterpret_cast<const char*>(sqlite3_column_text(row, i)));
            };
            const QByteArray accountId = QCryptographicHash::hash(value(0) + '\n' + value(1), QCryptographicHash::Sha256).toHex();
            const QString id = QString::fromLatin1("selective:" + accountId + ':' + value(2));
            const QString label = QObject::tr("%1 (selected folders)").arg(QString::fromUtf8(value(3)));
            const QString root = QString::fromUtf8(value(4));
            const QStringList children = QString::fromUtf8(value(5)).split(',', Qt::SkipEmptyParts);
            static_cast<QList<ExplorerNavigation::Library>*>(data)->append({id, label, root, QFileInfo(root).isDir(), children});
            return true;
        }, &groups) < 0)
        return;
    // Remembered destinations are not necessarily active sync roots.
    QSet<QString> activeIds;
    for (const auto& library : libraries)
        activeIds.insert(library.id);

    groups.erase(std::remove_if(groups.begin(), groups.end(),
        [&activeIds](const ExplorerNavigation::Library& group) {
            const QString parentId = group.id.section(':', -1);

            // A whole-library job takes precedence over its remembered group.
            if (activeIds.contains(parentId))
                return true;

            // Keep selective groups only while a mapped child job exists.
            return std::none_of(group.previousIds.cbegin(),
                                group.previousIds.cend(),
                [&activeIds](const QString& id) {
                    return activeIds.contains(id);
                });
        }), groups.end());

    QSet<QString> children;
    for (const auto& group : groups)
        for (const auto& id : group.previousIds)
            children.insert(id);
    libraries.erase(std::remove_if(libraries.begin(), libraries.end(), [&children](const ExplorerNavigation::Library& library) {
        return children.contains(library.id);
    }), libraries.end());
    libraries.append(groups);
}
#endif

void RepoService::refresh()
{
    if (in_refresh_) {
        return;
    }

    const std::vector<Account>& accounts = seafApplet->accountManager()->accounts();
    if (accounts.empty()) {
        in_refresh_ = false;
        return;
    }

    const Account *account = &accounts.front();

    if (!account->isValid()) {
        in_refresh_ = false;
        return;
    }

    in_refresh_ = true;

    if (!get_repo_reqs_.empty()) {
        for (std::list<GetRepoRequest*>::iterator pos = get_repo_reqs_.begin(); pos != get_repo_reqs_.end(); ++pos)
          delete (*pos);
        get_repo_reqs_.clear();
    }

    refreshLocalRepoList();

    synced_subfolders_.clear();
    if (synced_subfolder_db_) {

        char *zql = sqlite3_mprintf("SELECT repo_id, parent_repo_id, parent_path FROM SyncedSubfolder "
                                    "WHERE url = %Q AND username = %Q",
                                    account->serverUrl.toEncoded().data(),
                                    account->username.toUtf8().data());;
        sqlite_foreach_selected_row (synced_subfolder_db_, zql,
                                     loadSyncedFolderCB, &synced_subfolders_);
        sqlite3_free(zql);

        std::vector<CloneTask> tasks;
        const bool tasksAvailable = seafApplet->rpcClient()->getCloneTasks(&tasks) >= 0;

        QSet<QString> local_repos;
        for (size_t i = 0; i < tasks.size(); ++i) {
            if (tasks[i].state != "canceled" && !tasks[i].isSuccessful())
                local_repos.insert(tasks[i].repo_id);
        }
        for (size_t i = 0; i < local_repos_.size(); ++i) {
            local_repos.insert(local_repos_[i].id);
        }

        // A mapping may have been saved just before the clone is queued.
        // Filter this refresh's display without discarding the durable mapping.
        if (tasksAvailable) {
            synced_subfolders_.erase(std::remove_if(synced_subfolders_.begin(), synced_subfolders_.end(),
                [&local_repos](const SyncedSubfolder& folder) { return !local_repos.contains(folder.repoId()); }),
                synced_subfolders_.end());
        }
    }

    if (list_repo_req_) {
        disconnect(list_repo_req_, nullptr, this, nullptr);
        list_repo_req_->cancel();
        list_repo_req_->deleteLater();
    }

    list_repo_req_ = new ListReposRequest(*account);
    refresh_account_ = *account;
    // This authenticated list response is fresh evidence, not a cached badge.
    list_repo_req_->requireFreshConnectionEvidence();
    connect(list_repo_req_, SIGNAL(success(const std::vector<ServerRepo>&)),
            this, SLOT(onRefreshSuccess(const std::vector<ServerRepo>&)));
    connect(list_repo_req_, SIGNAL(failed(const ApiError&)),
            this, SLOT(onRefreshFailed(const ApiError&)));
    list_repo_req_->send();
}

void RepoService::onRefreshSuccess(const std::vector<ServerRepo>& repos)
{
    if (sender() != list_repo_req_) return;
    const Account current = seafApplet->accountManager()->currentAccount();
    if (current != refresh_account_ || current.token != refresh_account_.token) {
        in_refresh_ = false;
        refresh();
        return;
    }
    in_refresh_ = false;

    server_repos_ = repos;

    OpenLocalHelper::instance()->checkPendingOpenLocalRequest();

    // if we have local repo missed in server_repos
    // start a GetRepoRequest for it
    for (size_t i = 0; i < synced_subfolders_.size(); ++i) {
        bool found = false;
        for (size_t j = 0; j < server_repos_.size(); ++j) {
            if (synced_subfolders_[i].repoId() == server_repos_[j].id) {
                found = true;
                server_repos_[j].parent_repo_id = synced_subfolders_[i].parentRepoId();
                server_repos_[j].parent_path = synced_subfolders_[i].parentPath();
                break;
            }
        }
        // create GetRepoRequest
        if (!found)
            startGetRequestFor(synced_subfolders_[i].repoId());
    }

    if (synced_subfolder_db_) {
        const Account account = seafApplet->accountManager()->currentAccount();
        if (!account.isValid()) {
            return;
        }
        for (size_t i = 0; i < local_repos_.size(); ++i) {
            bool found = false;
            const LocalRepo& repo = local_repos_[i];

            // skip repos that do not belong to the current account
            if (repo.account != account) {
                continue;
            }
            for (size_t j = 0; j < server_repos_.size(); ++j) {
                if (repo.id == server_repos_[j].id) {
                    found = true;
                    break;
                }
            }
            // skip synced subfolders
            for (size_t j = 0; j < synced_subfolders_.size(); ++j) {
                if (synced_subfolders_[j].repoId() == repo.id) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                qWarning ("unsync local library %s/%s because you don't have permission to access it\n", repo.id.toUtf8().data(), repo.name.toUtf8().data());
                seafApplet->rpcClient()->unsync(repo.id);
            }
        }
    }

    if (get_repo_reqs_.empty())
        emit refreshSuccess(server_repos_);
}

void RepoService::onRefreshFailed(const ApiError& error)
{
    if (sender() != list_repo_req_) return;
    const Account current = seafApplet->accountManager()->currentAccount();
    if (current != refresh_account_ || current.token != refresh_account_.token) {
        in_refresh_ = false;
        refresh();
        return;
    }
    in_refresh_ = false;

    if (list_repo_req_->reply()->hasRawHeader("X-Seafile-Wiped")) {
        qWarning ("current device is marked to be remote wiped\n");
        // TODO: Remote wipe should be managed in a separate module, not here.
        if (!wipe_in_progress_) {
            wipe_in_progress_ = true;
            wipeLocalFiles();
        }
        return;
    }

    // for the new version of seafile server
    // we may have a 401 response whenever invalid token is used.
    // see more: https://github.com/haiwen/seahub/commit/94dcfe338a52304f5895914ac59540b6176c679e
    // but we only handle this error here to avoid complicate code since it is
    // general enough.
    // TODO move this handling to all possible cases
    if (error.type() == ApiError::HTTP_ERROR && error.httpErrorCode() == 401) {
        seafApplet->accountManager()->invalidateCurrentLogin();
        return;
    }

    QTimer::singleShot(kRetryRefreshReposInterval, this, SLOT(refresh()));
    emit refreshFailed(error);
}

void RepoService::refresh(bool force)
{
    if (!force || !in_refresh_) {
        refresh();
        return;
    }

    // Abort the current request and send another
    in_refresh_ = false;
    refresh();
}

ServerRepo
RepoService::getRepo(const QString& repo_id) const
{
    size_t n = server_repos_.size();
    for (size_t i = 0; i < n; i++) {
        const ServerRepo &repo = server_repos_[i];
        if (repo.id == repo_id) {
            return repo;
        }
    }

    return ServerRepo();
}

void RepoService::openLocalFile(const QString& repo_id,
                                const QString& path_in_repo,
                                QWidget *dialog_parent)
{
    if (path_in_repo.endsWith("/")) {
        openFolder(repo_id, path_in_repo.left(path_in_repo.size() - 1));
        return;
    }

    qInfo() << "[FileBrowser] double clicked file in search results" << path_in_repo;

    LocalRepo r;

    seafApplet->rpcClient()->getLocalRepo(repo_id, &r);

    if (r.isValid()) {
        QString local_path = ::pathJoin(r.worktree, path_in_repo);

        FileDownloadHelper::openFile(local_path, false);
    } else {
        ServerRepo repo = getRepo(repo_id);
        if (!repo.isValid()) {
            QString msg = tr("Unable to open file \"%1\" from nonexistent library \"%2\"").arg(path_in_repo).arg(repo_id);
            seafApplet->warningBox(msg);
            return;
        }

        const QString path = "/" + path_in_repo;
        //TODO select the correct account
        const Account account = seafApplet->accountManager()->currentAccount();
        if (!account.isValid()) {
            qWarning("no valid account found");
            return;
        }
        FileDownloadHelper *helper =
          new FileDownloadHelper(account, repo, path, dialog_parent);
        helper->setParent(dialog_parent);
        helper->start();
    }
}

void RepoService::openFolder(const QString &repo_id,
                             const QString &path_in_repo)
{
    qDebug("trying to open folder %s in library %s", path_in_repo.toUtf8().data(), repo_id.toUtf8().data());
    LocalRepo r;

    seafApplet->rpcClient()->getLocalRepo(repo_id, &r);

    if (r.isValid()) {
        QString local_path = ::pathJoin(r.worktree, path_in_repo);

        FileDownloadHelper::openFile(local_path, false);
    } else {
        QString fixed_path = path_in_repo == "." ? "/" : path_in_repo;
        ServerRepo repo = getRepo(repo_id);
        if (!repo.isValid()) {
            QString msg = tr("Unable to open file \"%1\" from nonexistent library \"%2\"").arg(path_in_repo).arg(repo_id);
            seafApplet->warningBox(msg);
            return;
        }

        //TODO select the correct account
        const Account account = seafApplet->accountManager()->currentAccount();
        if (!account.isValid()) {
            qWarning("no valid account found");
            return;
        }
        FileBrowserManager::getInstance()->openOrActivateDialog(account, repo, fixed_path);
    }
}

void RepoService::onGetRequestSuccess(const ServerRepo& repo)
{
    GetRepoRequest* req = qobject_cast<GetRepoRequest*>(sender());
    if (!req)
        return;

    SyncedSubfolderhasRepoID subfolder_helper(repo.id);
    std::vector<SyncedSubfolder>::iterator pos = std::find_if(synced_subfolders_.begin(), synced_subfolders_.end(), subfolder_helper);

    if (pos != synced_subfolders_.end()) {
        ServerRepo fixed_repo = repo;
        fixed_repo.parent_path = pos->parentPath();
        fixed_repo.parent_repo_id = pos->parentRepoId();
        server_repos_.push_back(fixed_repo);
    }

    // delete current request
    req->deleteLater();
    get_repo_reqs_.pop_front();

    // start the next request or mark it as success
    if (!get_repo_reqs_.empty())
        get_repo_reqs_.front()->send();
    else
        emit refreshSuccess(server_repos_);
}

void RepoService::onGetRequestFailed(const ApiError& /*error*/)
{
    GetRepoRequest* req = qobject_cast<GetRepoRequest*>(sender());
    if (!req)
        return;

    // delete current request
    req->deleteLater();
    get_repo_reqs_.pop_front();

    // start the next request or mark it as success
    if (!get_repo_reqs_.empty())
        get_repo_reqs_.front()->send();
    else
        emit refreshSuccess(server_repos_);
}

void RepoService::startGetRequestFor(const QString &repo_id)
{
    bool was_empty = get_repo_reqs_.empty();
    GetRepoRequest *req = new GetRepoRequest(seafApplet->accountManager()->currentAccount(), repo_id);
    get_repo_reqs_.push_back(req);
    connect(req, SIGNAL(success(const ServerRepo&)), this, SLOT(onGetRequestSuccess(const ServerRepo&)));
    connect(req, SIGNAL(failed(const ApiError&)), this, SLOT(onGetRequestFailed(const ApiError&)));
    if (was_empty)
        req->send();
}

void RepoService::saveSyncedSubfolder(const ServerRepo& subfolder)
{
    const std::vector<Account>& accounts = seafApplet->accountManager()->accounts();
    if (accounts.empty() || !subfolder.isSubfolder())
        return;
    if (!rememberSyncedSubfolder(accounts.front(), subfolder)) {
        qWarning("Could not save the synchronized subfolder mapping.");
        return;
    }

    // if we have it before
    RepohasRepoID<ServerRepo> repo_helper(subfolder.id);
    std::vector<ServerRepo>::iterator pos = std::find_if(server_repos_.begin(), server_repos_.end(), repo_helper);
    if (pos == server_repos_.end()) {
        server_repos_.push_back(subfolder);
    } else {
        pos->parent_path = subfolder.parent_path;
        pos->parent_repo_id = subfolder.parent_repo_id;
    }

    emit refreshSuccess(server_repos_);
}

bool RepoService::rememberSyncedSubfolder(const Account& account, const ServerRepo& subfolder)
{
    if (!synced_subfolder_db_ || !subfolder.isSubfolder())
        return false;
    char *zql = sqlite3_mprintf(
        "REPLACE INTO SyncedSubfolder(repo_id, parent_repo_id, url, username, "
        "parent_path) VALUES (%Q, %Q, %Q, %Q, %Q)",
        subfolder.id.toUtf8().data(), subfolder.parent_repo_id.toUtf8().data(),
        account.serverUrl.toEncoded().data(),
        account.username.toUtf8().data(),
        subfolder.parent_path.toUtf8().data());
    const bool ok = zql && sqlite_query_exec(synced_subfolder_db_, zql) == 0;
    sqlite3_free(zql);
#ifdef Q_OS_WIN
    if (ok)
        emit selectiveOverlayMappingsChanged();
#endif
    return ok;
}

QString RepoService::selectiveSyncRoot(const Account& account, const QString& parentId)
{
    if (!ensureSyncedSubfolderDatabase())
        return {};
    char* sql = sqlite3_mprintf("SELECT local_root FROM SelectiveSyncRoot "
                                "WHERE url = %Q AND username = %Q AND parent_repo_id = %Q",
                                account.serverUrl.toEncoded().constData(), account.username.toUtf8().constData(),
                                parentId.toUtf8().constData());
    QString root;
    if (sql) {
        sqlite_foreach_selected_row(synced_subfolder_db_, sql, [](sqlite3_stmt* row, void* data) {
            *static_cast<QString*>(data) = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(row, 0)));
            return true;
        }, &root);
        sqlite3_free(sql);
    }
    return root;
}

bool RepoService::rememberSelectiveSyncRoot(const Account& account, const ServerRepo& parent, const QString& root)
{
    if (!ensureSyncedSubfolderDatabase())
        return false;
    const QString previousRoot = selectiveSyncRoot(account, parent.id);
    if (previousRoot == root && !root.isEmpty())
        return true;
    if (root.isEmpty())
        return false;

    // A remembered root may change only when no active or queued
    // synchronization exists for this library or its mapped subfolders.
    auto* rpc = seafApplet->rpcClient();
    QMap<QString, QString> paths;
    std::vector<LocalRepo> repos;
    std::vector<CloneTask> tasks;

    if (!rpc->isConnected() ||
        !readSyncedSubfolderPaths(account, parent.id, paths) ||
        rpc->getCloneTasks(&tasks) < 0 ||
        rpc->listLocalRepos(&repos, false) < 0)
        return false;

    for (const auto& task : tasks) {
        if (task.state == "canceled" || task.isSuccessful())
            continue;
        if (task.repo_id == parent.id || paths.contains(task.repo_id))
            return false;
    }

    for (const auto& local : repos) {
        if (local.id == parent.id || paths.contains(local.id))
            return false;
    }

    char* sql = sqlite3_mprintf("INSERT OR REPLACE INTO SelectiveSyncRoot "
                                "(url, username, parent_repo_id, library_name, local_root) VALUES (%Q,%Q,%Q,%Q,%Q)",
                                account.serverUrl.toEncoded().constData(), account.username.toUtf8().constData(),
                                parent.id.toUtf8().constData(), parent.name.toUtf8().constData(),
                                root.toUtf8().constData());
    const bool saved = sql && sqlite_query_exec(synced_subfolder_db_, sql) == 0;
    sqlite3_free(sql);
#ifdef Q_OS_WIN
    if (saved)
        emit selectiveOverlayMappingsChanged();
#endif
    return saved && selectiveSyncRoot(account, parent.id) == root;
}

bool RepoService::readSyncedSubfolderPaths(const Account& account, const QString& parentId,
                                          QMap<QString, QString>& paths)
{
    if (!ensureSyncedSubfolderDatabase())
        return false;
    const char* sql = "SELECT repo_id, parent_repo_id, parent_path FROM SyncedSubfolder "
                      "WHERE url = ?1 AND username = ?2";
    sqlite3_stmt* raw = sqlite_query_prepare(synced_subfolder_db_, sql);
    if (!raw)
        return false;
    const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> statement(raw, sqlite3_finalize);
    if (sqlite3_bind_text(raw, 1, account.serverUrl.toEncoded().constData(), -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_text(raw, 2, account.username.toUtf8().constData(), -1, SQLITE_TRANSIENT) != SQLITE_OK)
        return false;
    QMap<QString, QPair<QString, QString>> mappings;
    int result;
    while ((result = sqlite3_step(raw)) == SQLITE_ROW) {
        const auto column = [raw](int i) {
            return QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(raw, i)));
        };
        mappings.insert(column(0), qMakePair(column(1), column(2)));
    }
    if (result != SQLITE_DONE)
        return false;

    // The cloud browser can record a folder relative to another virtual library.
    paths.clear();
    for (auto entry = mappings.cbegin(); entry != mappings.cend(); ++entry) {
        QString ancestor = entry.value().first;
        QString path = entry.value().second;
        QSet<QString> visited{entry.key()};
        while (ancestor != parentId && !visited.contains(ancestor)) {
            const auto mapping = mappings.constFind(ancestor);
            if (mapping == mappings.cend())
                break;
            visited.insert(ancestor);
            path = pathJoin(mapping.value().second, path);
            ancestor = mapping.value().first;
        }
        if (ancestor == parentId && !visited.contains(ancestor))
            paths.insert(entry.key(), path);
    }
    return true;
}

void RepoService::removeSyncedSubfolder(const QString& repo_id)
{
    if (synced_subfolder_db_) {
        char *zql = sqlite3_mprintf("DELETE FROM SyncedSubfolder WHERE repo_id = %Q", repo_id.toUtf8().data());
        sqlite_query_exec(synced_subfolder_db_, zql);
        sqlite3_free(zql);
#ifdef Q_OS_WIN
        emit selectiveOverlayMappingsChanged();
#endif
    }

    SyncedSubfolderhasRepoID subfolder_helper(repo_id);
    synced_subfolders_.erase(std::remove_if(synced_subfolders_.begin(), synced_subfolders_.end(), subfolder_helper), synced_subfolders_.end());

    const auto pos = std::remove_if(server_repos_.begin(), server_repos_.end(), [&repo_id](const ServerRepo& repo) {
        return repo.id == repo_id && repo.isSubfolder();
    });
    if (pos != server_repos_.end()) {
        server_repos_.erase(pos, server_repos_.end());

        emit refreshSuccess(server_repos_);
    }
}

void RepoService::removeCloudFileBrowserCache()
{
    QList<FileCache::CacheEntry> all_files =
        FileCache::instance()->getAllCachedFiles();
    const Account account = seafApplet->accountManager()->currentAccount();
    foreach (const FileCache::CacheEntry& entry, all_files) {
        if (account.getSignature() == entry.account_sig) {
            QString fullpath = DataManager::getLocalCacheFilePath(entry.repo_id, entry.path);
            QFileInfo fileinfo(fullpath);
            if (entry.seafile_mtime == fileinfo.lastModified().toMSecsSinceEpoch() && entry.seafile_size == fileinfo.size()) {
                ::unlink((const char*)(toCStr(fullpath)));
                FileCache::instance()->cleanUnModifiedCacheItemInDatabase(entry.file_id);
                printf ("removing unmodified cached file %s\n", toCStr(fullpath));
            }
        }
    }
}


void WipeFilesThread::run()
{
    for (size_t i = 0; i < local_repos_.size(); ++i) {
        const LocalRepo& repo = local_repos_[i];
        qWarning ("removing all files of repo %s: %s\n",
                  toCStr(repo.name),
                  toCStr(repo.worktree));
        if (repo.worktree.length() > 1) {
            delete_dir_recursively(repo.worktree);
        }
    }

    for (int i = 0; i < cached_files_.size(); i++) {
        ::unlink(toCStr(cached_files_[i]));
    }

    emit done();
}

void RepoService::wipeLocalFiles()
{
    const Account& account = seafApplet->accountManager()->currentAccount();

    // Collect repo worktrees
    std::vector<LocalRepo> repos_to_wipe;
    seafApplet->rpcClient()->listLocalRepos(&local_repos_);
    QStringList worktrees;
    for (size_t i = 0; i < local_repos_.size(); ++i) {
        const LocalRepo& repo = local_repos_[i];

        QString repo_server_url;
        if (seafApplet->rpcClient()->getRepoProperty(repo.id, "server-url", &repo_server_url) < 0) {
            continue;
        }
        if (QUrl(repo_server_url).host() != account.serverUrl.host()) {
            continue;
        }

        seafApplet->rpcClient()->unsync(repo.id);
        repos_to_wipe.push_back(repo);
    }

    // Collect files cached by cloud file browser
    QStringList cached_files;
    QList<FileCache::CacheEntry> all_files =
        FileCache::instance()->getAllCachedFiles();
    foreach (const FileCache::CacheEntry& entry, all_files) {
        if (account.getSignature() == entry.account_sig) {
            QString fullpath = DataManager::getLocalCacheFilePath(entry.repo_id, entry.path);
            cached_files << DataManager::getLocalCacheFilePath(entry.repo_id, entry.path);
        }
    }

    WipeFilesThread *wiper = new WipeFilesThread(repos_to_wipe, cached_files);
    connect(wiper, SIGNAL(done()), this, SLOT(onWiperDone()));

    QThreadPool::globalInstance()->start(wiper);
}

void RepoService::onWiperDone()
{
    RemoteWipeReportRequest *req = new RemoteWipeReportRequest(
        seafApplet->accountManager()->currentAccount());

    connect(req,
            SIGNAL(success()),
            this,
            SLOT(onRemoteWipeReportSuccess()));

    connect(req,
            SIGNAL(failed(const ApiError &)),
            this,
            SLOT(onRemoteWipeReportFailed(const ApiError &)));

    req->send();
}

void RepoService::onRemoteWipeReportSuccess()
{
    wipe_in_progress_ = false;
    RemoteWipeReportRequest* req = qobject_cast<RemoteWipeReportRequest*>(sender());
    req->deleteLater();
    seafApplet->accountManager()->invalidateCurrentLogin();
}

void RepoService::onRemoteWipeReportFailed(const ApiError& error)
{
    wipe_in_progress_ = false;
    RemoteWipeReportRequest* req = qobject_cast<RemoteWipeReportRequest*>(sender());
    req->deleteLater();
    seafApplet->accountManager()->invalidateCurrentLogin();
}
