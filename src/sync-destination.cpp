#include "sync-destination.h"

#include <QCoreApplication>

#include "configurator.h"
#include "rpc/clone-task.h"
#include "rpc/local-repo.h"
#include "rpc/rpc-client.h"
#include "seafile-applet.h"
#include "sync-paths.h"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

bool SyncDestination::writableDirectory(const QString& path)
{
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isAbsolute() || !info.isDir())
        return false;
#ifdef Q_OS_WIN
    const QString native = QDir::toNativeSeparators(path);
    HANDLE folder = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),
        FILE_LIST_DIRECTORY | FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (folder == INVALID_HANDLE_VALUE)
        return false;
    CloseHandle(folder);
    return true;
#else
    return info.isReadable() && info.isWritable();
#endif
}

bool SyncDestination::validateWorktree(const QString& path, const QString& repoId, QString* error)
{
    const auto fail = [error](const QString& text) {
        *error = text;
        return false;
    };
    const Configurator* config = seafApplet->configurator();
    if (SyncPaths::overlaps(path, SyncPaths::resolved(config->seafileDir())) ||
        SyncPaths::overlaps(path, SyncPaths::resolved(config->ccnetDir())))
        return fail(QObject::tr("The destination overlaps a Seafile configuration or data folder."));

    SeafileRpcClient* rpc = seafApplet->rpcClient();
    std::vector<LocalRepo> repos;
    std::vector<CloneTask> tasks;
    if (!rpc->isConnected() || rpc->listLocalRepos(&repos, false) < 0 || rpc->getCloneTasks(&tasks) < 0)
        return fail(QObject::tr("Cannot verify the destination with the local Seafile daemon. Try again when it is available."));

    for (const LocalRepo& repo : repos) {
        if ((!repoId.isEmpty() && repo.id == repoId) ||
            SyncPaths::overlaps(path, SyncPaths::resolved(repo.worktree)))
            return fail(QObject::tr("The destination or library conflicts with the synchronized library \"%1\".").arg(repo.name));
    }
    for (const CloneTask& task : tasks) {
        if (task.isSuccessful() || task.state == "canceled")
            continue;
        if ((!repoId.isEmpty() && task.repo_id == repoId) ||
            SyncPaths::overlaps(path, SyncPaths::resolved(task.worktree)))
            return fail(QObject::tr("The destination or library conflicts with the sync task for \"%1\".").arg(task.repo_name));
    }

    if (rpc->checkPathForClone(path, error) >= 0)
        return true;
    if (*error == "Worktree conflicts system path")
        return fail(QObject::tr("The destination conflicts with a Seafile system path."));
    if (*error == "Worktree conflicts existing repo")
        return fail(QObject::tr("The destination conflicts with another synchronized library or sync task."));
    if (*error == "Worktree cannot be drive root directory")
        return fail(QObject::tr("Choose a folder below the drive root."));
    if (error->isEmpty())
        return fail(QObject::tr("The local Seafile daemon could not validate the destination."));
    return false;
}
