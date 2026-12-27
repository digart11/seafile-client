#ifndef SEAFILE_CLIENT_REPO_SERVICE_H_
#define SEAFILE_CLIENT_REPO_SERVICE_H_

#include <vector>
#include <QObject>
#include <QRunnable>
#include <QMap>
#include <QDeadlineTimer>

#include "utils/singleton.h"
#include "rpc/local-repo.h"
#include "api/server-repo.h"
#ifdef Q_OS_WIN
#include "selective-overlay.h"
#include "utils/explorer-navigation.h"
#endif

class QTimer;

class ApiError;
class ListReposRequest;
class GetRepoRequest;

struct sqlite3;


class RepoService : public QObject {
    SINGLETON_DEFINE(RepoService)
    Q_OBJECT
public:
    void start();
    void stop();

    const std::vector<ServerRepo>& serverRepos() const { return server_repos_; }

    const std::vector<LocalRepo>& localRepos() const { return local_repos_; }

    ServerRepo getRepo(const QString& repo_id) const;

    void saveSyncedSubfolder(const ServerRepo& subfolder);
    bool rememberSyncedSubfolder(const Account& account, const ServerRepo& subfolder);
    bool readSyncedSubfolderPaths(const Account& account, const QString& parentId,
                                  QMap<QString, QString>& paths);
    QString selectiveSyncRoot(const Account& account, const QString& parentId);
    bool rememberSelectiveSyncRoot(const Account& account, const ServerRepo& parent, const QString& root);
    void removeSyncedSubfolder(const QString& repo_id);

    void refreshLocalRepoList();
#ifdef Q_OS_WIN
    static bool explorerLibraries(QList<ExplorerNavigation::Library>& libraries);
    bool refreshExplorerNavigation();
    void observeLocalRepo(const QString& repoId, const LocalRepo& repo);
    QMap<QString, SelectiveOverlay::Root> selectiveOverlayRoots();
#endif

    void refresh(bool force);

    void openLocalFile(const QString& repo_id,
                       const QString& path_in_repo,
                       QWidget *dialog_parent=0);

    void openRepoOnSeahub(const QString& repo_id);

    void openFolder(const QString &repo_id,
                    const QString &path_in_repo);
    void removeCloudFileBrowserCache();

public slots:
    void refresh();

private slots:
    void onRefreshSuccess(const std::vector<ServerRepo>& repos);
    void onRefreshFailed(const ApiError& error);

    void onGetRequestSuccess(const ServerRepo& repo);
    void onGetRequestFailed(const ApiError& error);

    void onWiperDone();

    void onRemoteWipeReportSuccess();
    void onRemoteWipeReportFailed(const ApiError& error);

signals:
    void refreshSuccess(const std::vector<ServerRepo>& repos);
    void refreshFailed(const ApiError& error);
#ifdef Q_OS_WIN
    void selectiveOverlayMappingsChanged();
    void localRepoSnapshotObserved(const std::vector<LocalRepo>& repos);
#endif

private:
    bool ensureSyncedSubfolderDatabase();
#ifdef Q_OS_WIN
    void addSelectiveExplorerRoots(QList<ExplorerNavigation::Library>& libraries);
    void observeLocalRepos(const std::vector<LocalRepo>& repos);
    void updateLibraryIcons(const QMap<QString, QString>& worktrees);

    QMap<QString, QString> observed_worktrees_;
    void applyLibraryIconWithRetry(const QString& root);
    QMap<QString, bool> library_icon_targets_;
    QMap<QString, QPair<int, QDeadlineTimer>> library_icon_retries_;
    bool icon_mappings_dirty_ = false;
#endif
    Q_DISABLE_COPY(RepoService)
    ~RepoService();

    RepoService(QObject *parent=0);

    void startGetRequestFor(const QString &repo_id);
    void wipeLocalFiles();

    ListReposRequest *list_repo_req_;
    Account refresh_account_;
    std::list<GetRepoRequest*> get_repo_reqs_;
    struct sqlite3 *synced_subfolder_db_;

    std::vector<ServerRepo> server_repos_;
    std::vector<LocalRepo> local_repos_;

    QTimer *refresh_timer_;
    bool in_refresh_;

    bool wipe_in_progress_;
};


class WipeFilesThread : public QObject, public QRunnable
{
    Q_OBJECT
public:
    WipeFilesThread(const std::vector<LocalRepo>& local_repos,
                    const QStringList& cached_files)
        : local_repos_(local_repos),
          cached_files_(cached_files) {};

    void run();

signals:
    void done();

private:
    const std::vector<LocalRepo> local_repos_;
    const QStringList cached_files_;
};

#endif // SEAFILE_CLIENT_REPO_SERVICE_H_
