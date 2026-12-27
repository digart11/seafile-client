#include "selective-sync-dialog.h"

#include <QtWidgets>
#include <QStorageInfo>
#include "sync-selection.h"
#include <algorithm>
#include <functional>
#include <utility>

#include "account-scope.h"
#include "account-mgr.h"
#include "api/api-error.h"
#include "api/requests.h"
#include "configurator.h"
#include "filebrowser/file-browser-requests.h"
#include "repo-service.h"
#include "rpc/clone-task.h"
#include "rpc/rpc-client.h"
#include "seafile-applet.h"
#include "sync-destination.h"
#include "sync-paths.h"
#include "ui/cloud-folder.h"
#include "ui/download-repo-dialog.h"
#include "ui/secondary-theme.h"
#include "utils/utils.h"
#ifdef Q_OS_WIN
#include "utils/utils-win.h"
#endif

namespace {
enum ItemRole { PathRole = Qt::UserRole, LoadedRole, LoadingRole, RepoIdRole, DisplayCheckRole, DirectFilesRole };

bool overlapsServerPath(const QString& first, const QString& second)
{
    return first == second || first.startsWith(second + '/') || second.startsWith(first + '/');
}

struct SyncJob {
    QString id;
    QString path;
    QString worktree;
    QString status;
    bool pending;
    bool available;
};

bool isLocalAlias(const QFileInfo& info)
{
    return info.isSymLink()
#if QT_VERSION >= QT_VERSION_CHECK(6, 2, 0)
        || info.isJunction()
#endif
        ;
}

bool readNativeSyncState(const Account& account, std::vector<LocalRepo>& repos, std::vector<CloneTask>& tasks)
{
    auto* rpc = seafApplet->rpcClient();
    return AccountScope::matches(account, seafApplet->accountManager()->currentAccount()) &&
           rpc->isConnected() && rpc->getCloneTasks(&tasks) >= 0 && rpc->listLocalRepos(&repos, false) >= 0;
}

bool jobsForLibrary(const Account& account, const QString& id, const std::vector<LocalRepo>& repos,
                    const std::vector<CloneTask>& tasks, QList<SyncJob>& jobs)
{
    QMap<QString, QString> paths;
    if (!RepoService::instance()->readSyncedSubfolderPaths(account, id, paths))
        return false;
    paths.insert(id, QStringLiteral("/"));
    QSet<QString> queued;
    for (const auto& task : tasks) {
        if (!task.isDisplayable() || !paths.contains(task.repo_id))
            continue;
        queued.insert(task.repo_id);
        jobs.append({task.repo_id, paths.value(task.repo_id), task.worktree,
                     task.state == "error" ? QObject::tr("Error") : QObject::tr("Pending"), true, false});
    }
    for (const auto& local : repos) {
        if (paths.contains(local.id) && !queued.contains(local.id))
            jobs.append({local.id, paths.value(local.id), local.worktree,
                         local.worktree_invalid ? QObject::tr("Unavailable")
                             : !local.auto_sync ? QObject::tr("Paused") : QObject::tr("Linked"),
                         false, !local.worktree_invalid && local.auto_sync});
    }
    return true;
}

class SelectiveSyncDialog : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(SelectiveSyncDialog)

public:
    SelectiveSyncDialog(const Account& account, const ServerRepo& repo, bool setup, QWidget* parent, bool managed = false)
        : QDialog(parent), account_(account), repo_(repo), setup_(setup), managed_(managed)
    {
        // Managed workers are never shown. Avoid creating a hidden widget
        // tree and making a second state query for every selected library.
        if (managed_)
            return;
        setWindowTitle(setup ? tr("Set up library synchronization") : tr("Select folders to sync"));
        resize(720, 530);
        auto* layout = new QVBoxLayout(this);
        auto* explanation = new QLabel(tr("Choose what to synchronize from %1.")
                                          .arg(repo.name));
        explanation->setTextFormat(Qt::PlainText);
        explanation->setWordWrap(true);
        layout->addWidget(explanation);

        auto* rootLabel = new QLabel(tr("Local root"));
        auto* destination = new QHBoxLayout;
        localRoot_ = new QLineEdit;
        localRoot_->setPlaceholderText(tr("Choose a folder for these downloads"));
        rootLabel->setBuddy(localRoot_);
        browse_ = new QPushButton(tr("Browse…"));
        destination->addWidget(localRoot_);
        destination->addWidget(browse_);
        layout->addWidget(rootLabel);
        layout->addLayout(destination);
        const QString saved = RepoService::instance()->selectiveSyncRoot(account_, repo_.id);
        setLocalRoot(saved.isEmpty() && SyncPaths::validFolderName(repo.name)
            ? QDir(CloudFolder::defaultSyncParent()).filePath(repo.name) : saved);
        localRoot_->setReadOnly(true);
        browse_->setEnabled(false);
        connect(browse_, &QPushButton::clicked, this, [this] {
            const QString start = localRoot_->text().isEmpty() ? CloudFolder::defaultSyncParent() : localRoot_->text();
            const QString chosen = QFileDialog::getExistingDirectory(this, tr("Choose the local root"), start);
            if (!chosen.isEmpty()) {
                setLocalRoot(SyncPaths::resolved(chosen));
                updateButtons();
            }
        });

        if (repo.encrypted) {
            auto* row = new QHBoxLayout;
            auto* passwordLabel = new QLabel(tr("Library password"));
            auto* password = new QLineEdit;
            password->setEchoMode(QLineEdit::Password);
            passwordLabel->setBuddy(password);
            auto* unlock = new QPushButton(tr("Unlock folders"));
            row->addWidget(passwordLabel);
            row->addWidget(password);
            row->addWidget(unlock);
            layout->addLayout(row);
            connect(unlock, &QPushButton::clicked, this, [this, password, unlock] {
                const QString entered = password->text().trimmed();
                if (entered.isEmpty() || !currentAccountMatches())
                    return;
                unlock->setEnabled(false);
                auto* request = new SetRepoPasswordRequest(account_, repo_.id, entered);
                request->setParent(this);
                connect(request, &SeafileApiRequest::failed, this, [this, request, unlock](const ApiError& error) {
                    request->deleteLater();
                    unlock->setEnabled(true);
                    treeMessage_->setText(tr("Could not unlock the library: %1").arg(error.toString()));
                });
                connect(request, &SetRepoPasswordRequest::success, this, [this, request, password, unlock, entered] {
                    request->deleteLater();
                    password_ = entered;
                    password->clear();
                    password->setEnabled(false);
                    unlock->setText(tr("Unlocked"));
                    root_->setExpanded(true);
                    loadFolders(root_);
                    updateButtons();
                });
                request->send();
            });
        }

        tree_ = new QTreeWidget;
        tree_->setHeaderLabels({tr("Server folders"), tr("Status")});
        tree_->header()->setStretchLastSection(false);
        tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree_->header()->setSectionResizeMode(1, QHeaderView::Interactive);
        tree_->setColumnWidth(1, 175);
        tree_->setAccessibleName(tr("Server folders to sync"));
        layout->addWidget(tree_, 2);
        root_ = new QTreeWidgetItem(tree_, QStringList{setup ? tr("Synchronize everything") : repo.name});
        root_->setData(0, PathRole, "/");
        root_->setCheckState(0, setup ? Qt::Checked : Qt::Unchecked);
        if (setup)
            selectedPaths_.insert(QStringLiteral("/"));
        if (!setup)
            root_->setFlags(root_->flags() & ~Qt::ItemIsUserCheckable);
        root_->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        treeMessage_ = new QLabel;
        treeMessage_->setTextFormat(Qt::PlainText);
        treeMessage_->setWordWrap(true);
        layout->addWidget(treeMessage_);
        selectionNote_ = new QLabel;
        selectionNote_->setWordWrap(true);
        layout->addWidget(selectionNote_);
        preview_ = new QPlainTextEdit;
        preview_->setReadOnly(true);
        preview_->setAccessibleName(tr("Local destination paths"));
        preview_->setMaximumHeight(83);
        layout->addWidget(preview_);

        active_ = new QTreeWidget;
        active_->setRootIsDecorated(false);
        active_->setHeaderLabels({tr("Server folder"), tr("Local path"), tr("Status")});
        active_->setAccessibleName(tr("Current subfolder synchronization"));
        active_->header()->setStretchLastSection(false);
        active_->header()->setSectionResizeMode(0, QHeaderView::Interactive);
        active_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
        active_->header()->setSectionResizeMode(2, QHeaderView::Interactive);
        active_->setColumnWidth(0, 150);
        active_->setColumnWidth(2, 165);
        layout->addWidget(active_, 1);
        status_ = new QLabel;
        status_->setTextFormat(Qt::PlainText);
        status_->setWordWrap(true);
        layout->addWidget(status_);

        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
        start_ = buttons->addButton(tr("Start sync"), QDialogButtonBox::ActionRole);
        stop_ = buttons->addButton(tr("Stop selected sync…"), QDialogButtonBox::ActionRole);
        auto* refresh = buttons->addButton(tr("Refresh"), QDialogButtonBox::ActionRole);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(tree_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) { loadFolders(item); });
        connect(localRoot_, &QLineEdit::textChanged, this, [this] { updateButtons(); });
        connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
            if (column == 0 && item->data(0, DisplayCheckRole).isValid() &&
                item->checkState(0) != item->data(0, DisplayCheckRole).toInt())
                updateChecks(item);
        });
        connect(active_, &QTreeWidget::itemSelectionChanged, this, [this] { updateButtons(); });
        connect(start_, &QPushButton::clicked, this, [this] { startBatch(); });
        connect(stop_, &QPushButton::clicked, this, [this] { stopSync(); });
        connect(refresh, &QPushButton::clicked, this, [this] {
            if (!busy_) {
                refreshState();
                root_->setExpanded(true);
                loadFolders(root_);
            }
        });
        refreshState();
        root_->setExpanded(true);
        loadFolders(root_);
    }

    bool queuedFolders() const { return queuedFolders_; }
    bool queuedWholeLibrary() const { return queuedWholeLibrary_; }

    QString prepareManagedAdditions(const QString& destination, const QStringList& paths, const QString& password,
                                    const QSet<QString>& replacing = {})
    {
        preflightReplacing_ = replacing;
        const QString typedRoot = QDir::fromNativeSeparators(destination);
        if (paths.contains(QStringLiteral("/")) && isLocalAlias(QFileInfo(typedRoot)))
            return tr("Choose a real local folder, not a symbolic link or junction.");
        batchRoot_ = SyncPaths::resolved(destination);
        password_ = password;
        mergePaths_.clear();
        mergeConfirmed_ = false;
        if (managed_ && !batchRoot_.isEmpty()) {
            for (const auto& path : paths) {
                const QString target = path == "/" ? batchRoot_ : localTarget(path);
                const QFileInfo info(target);
                if (info.isDir() && !isLocalAlias(info) &&
                    SyncPaths::same(target, SyncPaths::resolved(target)) && !emptyFolder(target))
                    mergePaths_.insert(path);
            }
        }
        return validateBatch(paths);
    }

    QStringList managedMergeDescriptions() const
    {
        QStringList descriptions;
        for (const auto& path : mergePaths_)
            descriptions.append(repo_.name + path + "  ->  " +
                QDir::toNativeSeparators(path == "/" ? batchRoot_ : localTarget(path)));
        descriptions.sort();
        return descriptions;
    }

    void submitManagedAdditions(const QStringList& paths, bool mergeConfirmed,
                                const std::function<void(const QString&)>& complete)
    {
        preflightReplacing_.clear(); // Never bypass native validation during submission.
        completion_ = complete;
        mergeConfirmed_ = mergeConfirmed;
        if (!mergePaths_.isEmpty() && !mergeConfirmed_) {
            finishBatch(tr("Existing-folder synchronization was not confirmed."));
            return;
        }
        const QString error = validateBatch(paths);
        if (!error.isEmpty()) {
            finishBatch(error);
            return;
        }
        startPreparedBatch(paths);
    }

private:
    using ActiveFolder = SyncJob;

    bool currentAccountMatches() const
    {
        const Account current = seafApplet->accountManager()->currentAccount();
        return current == account_ && current.token == account_.token;
    }

    bool readState(QList<ActiveFolder>& folders, bool& wholeLibrary) const
    {
        std::vector<LocalRepo> repos;
        std::vector<CloneTask> tasks;
        QList<SyncJob> jobs;
        if (!readNativeSyncState(account_, repos, tasks) ||
            !jobsForLibrary(account_, repo_.id, repos, tasks, jobs))
            return false;
        for (const auto& job : jobs) {
            if (preflightReplacing_.contains(job.id)) continue;
            if (job.path == "/")
                wholeLibrary = true;
            else
                folders.append(job);
        }
        return true;
    }

    void refreshState()
    {
        QList<ActiveFolder> folders;
        wholeLibrary_ = false;
        stateAvailable_ = readState(folders, wholeLibrary_);
        if (stateAvailable_) {
            activeFolders_ = folders;
            for (auto it = selectedPaths_.begin(); it != selectedPaths_.end();) {
                if (wholeLibrary_ || overlapsActive(*it))
                    it = selectedPaths_.erase(it);
                else
                    ++it;
            }
        }
        renderChecks();
        active_->clear();
        active_->setVisible(!setup_ || !folders.isEmpty());
        for (const auto& folder : folders) {
            auto* item = new QTreeWidgetItem(active_, {folder.path, QDir::toNativeSeparators(folder.worktree), folder.status});
            item->setToolTip(0, item->text(0));
            item->setToolTip(1, item->text(1));
            item->setToolTip(2, item->text(2));
            item->setData(0, RepoIdRole, folder.id);
        }
        if (stateAvailable_ && !folders.isEmpty()) {
            const QString savedRoot = RepoService::instance()->selectiveSyncRoot(account_, repo_.id);
            if (!savedRoot.isEmpty())
                setLocalRoot(savedRoot);
        }
        status_->setText(!stateAvailable_ ? tr("Cannot verify sync state. Reconnect or reopen this dialog, then refresh.")
            : wholeLibrary_ ? tr("Whole-library sync is active or queued. Use Manage to stop whole-library sync or cancel its download before adding folders. Stopping sync keeps existing files.")
            : tr("Checked active folders are locked. Select new folders to add them, or use Stop selected sync to disconnect an existing folder."));
        updateButtons();
    }

    void loadFolders(QTreeWidgetItem* item)
    {
        if (repo_.encrypted && password_.isEmpty()) {
            treeMessage_->setText(tr("Unlock the library to browse its folders."));
            return;
        }
        if (item->data(0, LoadedRole).toBool() || item->data(0, LoadingRole).toBool() || !currentAccountMatches())
            return;
        const QString path = item->data(0, PathRole).toString();
        item->setData(0, LoadingRole, true);
        treeMessage_->setText(tr("Loading %1…").arg(path));
        auto* request = new GetDirentsRequest(account_, repo_.id, path);
        request->setParent(this);
        const auto failed = [this, item, request, path](const ApiError& error) {
            request->deleteLater();
            item->setData(0, LoadingRole, false);
            item->setExpanded(false);
            treeMessage_->setText(tr("Could not load %1. Expand it again to retry. %2").arg(path, error.toString()));
        };
        connect(request, &GetDirentsRequest::failed, this, failed);
        connect(request, &SeafileApiRequest::failed, this, failed);
        connect(request, &GetDirentsRequest::success, this,
            [this, item, request, path](bool, const QList<SeafDirent>& dirents, const QString&) {
                request->deleteLater();
                item->setData(0, LoadingRole, false);
                if (!currentAccountMatches()) {
                    refreshState();
                    return;
                }
                const QSignalBlocker blocker(tree_);
                item->setData(0, LoadedRole, true);
                QSet<QString> seen;
                for (const auto& dirent : dirents) {
                    const QString& name = dirent.name;
                    if (!dirent.isDir() || name.isEmpty() || name == "." || name == ".." ||
                        name.contains('/') || name.contains('\\') || name.contains(QChar::Null) || seen.contains(name))
                        continue;
                    seen.insert(name);
                    auto* child = new QTreeWidgetItem(item, QStringList{name});
                    child->setData(0, PathRole, (path == "/" ? path : path + '/') + name);
                    child->setCheckState(0, Qt::Unchecked);
                    child->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
                }
                item->sortChildren(0, Qt::AscendingOrder);
                item->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
                treeMessage_->clear();
                renderChecks();
                updateButtons();
            });
        request->send();
    }

    // Explicit new selections are separate from the displayed live sync state.
    static bool covers(const QString& parent, const QString& path)
    {
        return SyncSelection::covers(parent, path);
    }

    bool overlapsActive(const QString& path) const
    {
        for (const auto& folder : activeFolders_)
            if (covers(folder.path, path) || covers(path, folder.path))
                return true;
        return false;
    }

    QStringList checkedPaths() const
    {
        QStringList paths;
        for (const auto& path : selectedPaths_)
            if (!wholeLibrary_ && !overlapsActive(path))
                paths.append(path);
        paths.sort();
        return paths;
    }

    void renderChecks()
    {
        const QSignalBlocker blocker(tree_);
        for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
            auto* item = *it;
            const QString path = item->data(0, PathRole).toString();
            bool active = wholeLibrary_;
            bool activeBelow = false;
            QString status = wholeLibrary_ ? tr("Whole library configured") : QString();
            for (const auto& folder : activeFolders_) {
                if (covers(folder.path, path)) {
                    active = true;
                    status = folder.path == path ? folder.status : tr("Included in folder sync");
                    break;
                }
                if (covers(path, folder.path))
                    activeBelow = true;
            }
            bool selected = false;
            bool selectedBelow = false;
            for (const auto& pending : selectedPaths_) {
                if (covers(pending, path))
                    selected = true;
                else if (covers(path, pending))
                    selectedBelow = true;
            }
            const bool locked = !stateAvailable_ || active || activeBelow ||
                                (item == root_ && !setup_);
            // Keep the item enabled for expansion/inspection, but remove checkbox editing.
            auto flags = item->flags();
            flags.setFlag(Qt::ItemIsUserCheckable, !locked);
            item->setFlags(flags);
            const auto state = active || selected ? Qt::Checked :
                activeBelow || selectedBelow ? Qt::PartiallyChecked : Qt::Unchecked;
            item->setData(0, DisplayCheckRole, static_cast<int>(state));
            item->setCheckState(0, state);
            if (!active && activeBelow)
                status = tr("Contains configured folders");
            else if (!active && selected)
                status = tr("Selected to add");
            else if (!active && selectedBelow)
                status = tr("Contains new selections");
            if (!stateAvailable_ && (active || activeBelow))
                status = tr("Last known state");
            item->setText(1, status);
            item->setToolTip(1, status);
        }
    }

    void updateChecks(QTreeWidgetItem* item)
    {
        const QString path = item->data(0, PathRole).toString();
        if (!stateAvailable_ || busy_ || wholeLibrary_ || overlapsActive(path) ||
            (item == root_ && !setup_)) {
            renderChecks();
            return;
        }
        if (item->checkState(0) == Qt::Checked) {
            // Selecting a parent supersedes its pending children.
            bool alreadyCovered = false;
            for (auto it = selectedPaths_.begin(); it != selectedPaths_.end();) {
                if (*it != path && covers(*it, path))
                    alreadyCovered = true;
                if (covers(path, *it))
                    it = selectedPaths_.erase(it);
                else
                    ++it;
            }
            if (!alreadyCovered)
                selectedPaths_.insert(path);
        } else {
            // Excluding a child of a selected parent keeps the loaded sibling branches.
            // Do not implicitly convert selected children into whole-library sync.
            QString selectedAncestor;
            for (auto it = selectedPaths_.begin(); it != selectedPaths_.end();) {
                if (*it != path && covers(*it, path)) {
                    selectedAncestor = *it;
                    it = selectedPaths_.erase(it);
                } else if (covers(path, *it)) {
                    it = selectedPaths_.erase(it);
                } else {
                    ++it;
                }
            }
            if (!selectedAncestor.isEmpty()) {
                for (auto* branch = item; branch->parent(); branch = branch->parent()) {
                    auto* parent = branch->parent();
                    for (int i = 0; i < parent->childCount(); ++i) {
                        auto* sibling = parent->child(i);
                        if (sibling == branch)
                            continue;
                        const QString siblingPath = sibling->data(0, PathRole).toString();
                        if (!overlapsActive(siblingPath))
                            selectedPaths_.insert(siblingPath);
                    }
                    if (parent->data(0, PathRole).toString() == selectedAncestor)
                        break;
                }
            }
        }
        renderChecks();
        updateButtons();
    }

    void updateButtons()
    {
        const auto paths = checkedPaths();
        const bool entire = paths == QStringList{"/"};
        const bool supported = account_.serverInfo.majorVersion == 0 || account_.isAtLeastVersion(4, 1, 0);
        const bool hasActiveFolders = active_->topLevelItemCount() > 0;
        const bool rootLocked = busy_ || !stateAvailable_ || wholeLibrary_ || hasActiveFolders;
        localRoot_->setReadOnly(rootLocked);
        browse_->setEnabled(!rootLocked);

        const bool knownActiveRoot = !hasActiveFolders ||
            !RepoService::instance()->selectiveSyncRoot(account_, repo_.id).isEmpty();

        start_->setEnabled(!busy_ && stateAvailable_ && !wholeLibrary_ && knownActiveRoot &&
                           (!repo_.encrypted || !password_.isEmpty()) &&
                           !localRoot_->text().isEmpty() && !paths.isEmpty() && (entire || supported));
        stop_->setEnabled(!busy_ && stateAvailable_ && active_->currentItem());
        QString note = entire ? tr("Everything includes files in the library root.")
            : !supported ? tr("This server version only supports whole-library synchronization.")
            : tr("Selected folders sync with all their contents. Files directly in the library root or in partially selected parent folders are excluded.");
        const QString typedRoot = QDir::fromNativeSeparators(localRoot_->text());
        const QString resolved = SyncPaths::resolved(typedRoot);
#ifdef Q_OS_WIN
        if (!resolved.isEmpty() && utils::win::isNetworkDevice(resolved))
            note += ' ' + tr("Changes on network drives may require periodic synchronization.");
#endif
        selectionNote_->setText(note);
        const QDir local(resolved.isEmpty() ? typedRoot : resolved);
        QStringList targets;
        if (!localRoot_->text().isEmpty())
            for (const auto& path : paths)
                targets << QDir::toNativeSeparators(entire ? local.path() : local.filePath(path.mid(1)));
        const QString text = targets.join('\n');
        if (preview_->toPlainText() != text)
            preview_->setPlainText(text);
    }

    void setLocalRoot(const QString& path)
    {
        localRoot_->setText(QDir::toNativeSeparators(path));
        localRoot_->setToolTip(localRoot_->text());
    }

    // Conversion preflight ignores only explicitly approved outgoing jobs.
    // The native daemon check is mandatory again after those jobs disappear.
    bool validateDestination(const QString& target, const QString& id, QString* error) const
    {
        if (preflightReplacing_.isEmpty())
            return SyncDestination::validateWorktree(target, id, error);
        const auto* config = seafApplet->configurator();
        if (SyncPaths::overlaps(target, SyncPaths::resolved(config->seafileDir())) ||
            SyncPaths::overlaps(target, SyncPaths::resolved(config->ccnetDir()))) {
            *error = tr("Destination overlaps Seafile internal storage.");
            return false;
        }
        std::vector<LocalRepo> repos;
        std::vector<CloneTask> tasks;
        if (!readNativeSyncState(account_, repos, tasks)) {
            *error = tr("Cannot verify live sync jobs.");
            return false;
        }
        for (const auto& repo : repos) {
            if (!preflightReplacing_.contains(repo.id) &&
                ((!id.isEmpty() && repo.id == id) || SyncPaths::overlaps(target, SyncPaths::resolved(repo.worktree)))) {
                *error = tr("Destination overlaps another active sync job.");
                return false;
            }
        }
        for (const auto& task : tasks) {
            if (task.isSuccessful() || task.state == "canceled") continue;
            if ((!id.isEmpty() && task.repo_id == id) || SyncPaths::overlaps(target, SyncPaths::resolved(task.worktree))) {
                *error = tr("Destination overlaps a queued sync job.");
                return false;
            }
        }
        return true;
    }

    QString validateTarget(const QString& serverPath, const QString& virtualId = QString(), bool reserve = false) const
    {
        const QString rootError = validateRoot(false, reserve);
        if (!rootError.isEmpty())
            return rootError;

        const QStringList components = serverPath.mid(1).split('/');
        QString directory = batchRoot_;
        for (int index = 0; index < components.size(); ++index) {
            const QString& name = components.at(index);
            if (!SyncPaths::validFolderName(name))
                return tr("%1 contains a folder name that is invalid locally.").arg(serverPath);
            const QString next = QDir(directory).filePath(name);
            const bool leaf = index + 1 == components.size();
            const bool occupied = SyncPaths::occupied(next);
            if (leaf) {
                if (occupied && (!managed_ || isLocalAlias(QFileInfo(next)) ||
                    !SyncPaths::same(next, SyncPaths::resolved(next)) ||
                    !SyncDestination::writableDirectory(next) ||
                    (!emptyFolder(next) && !mergePaths_.contains(serverPath))))
                    return tr("A file or folder already exists at %1. Choose a different root or deselect %2.")
                        .arg(QDir::toNativeSeparators(next), serverPath);
                if (account_.hasDisableSyncWithAnyFolder() &&
                    !SyncPaths::contains(SyncPaths::resolved(seafApplet->configurator()->worktreeDir()), next))
                    return tr("Your organization requires synchronization folders inside the configured Seafile folder.");
                QString error;
                if (!validateDestination(next, virtualId, &error))
                    return tr("%1\n%2").arg(QDir::toNativeSeparators(next), error);
            } else if (occupied) {
                const QFileInfo info(next);
                const QString actual = SyncPaths::resolved(next);
                if (isLocalAlias(info) || !SyncDestination::writableDirectory(next) || !SyncPaths::same(next, actual) ||
                    QFileInfo(actual).fileName() != name)
                    return tr("An intermediate folder conflicts with the selected path: %1.")
                        .arg(QDir::toNativeSeparators(next));
            }
            if (reserve && !occupied && !QDir(directory).mkdir(name))
                return tr("Could not create %1. Check the destination and try again.").arg(QDir::toNativeSeparators(next));
            if (reserve && (!SyncPaths::same(next, SyncPaths::resolved(next)) || !SyncDestination::writableDirectory(next)))
                return tr("The destination changed while preparing %1.").arg(QDir::toNativeSeparators(next));
            directory = next;
        }
        return {};
    }

    QString localTarget(const QString& path) const
    {
        return QDir(batchRoot_).filePath(path.mid(1));
    }

    QString validateRoot(bool entire, bool reserve = false) const
    {
        const QFileInfo root(batchRoot_);
        if (!SyncPaths::same(batchRoot_, SyncPaths::resolved(batchRoot_)) ||
            QDir(batchRoot_).isRoot() || !SyncPaths::validFolderName(root.fileName()))
            return tr("Choose a valid local folder below the drive root.");
        const bool occupied = SyncPaths::occupied(batchRoot_);
        if (occupied ? !SyncDestination::writableDirectory(batchRoot_)
                     : !SyncDestination::writableDirectory(root.absolutePath()))
            return tr("Choose a writable local root with an existing parent directory.");
        if (entire) {
            if (occupied && (isLocalAlias(root) ||
                (!emptyFolder(batchRoot_) && !(managed_ && mergePaths_.contains(QStringLiteral("/"))))))
                return tr("Choose a new or empty folder, or confirm merging an existing directory in Manage.");
            if (account_.hasDisableSyncWithAnyFolder() &&
                !SyncPaths::contains(SyncPaths::resolved(seafApplet->configurator()->worktreeDir()), batchRoot_))
                return tr("Your organization requires synchronization folders inside the configured Seafile folder.");
            QString error;
            if (!validateDestination(batchRoot_, repo_.id, &error))
                return error;
        }
        if (reserve && !occupied && !QDir(root.absolutePath()).mkdir(root.fileName()))
            return tr("Could not create the local root. The destination may have changed.");
        if (reserve && (!SyncPaths::same(batchRoot_, SyncPaths::resolved(batchRoot_)) ||
                        !SyncDestination::writableDirectory(batchRoot_) ||
                        (entire && (isLocalAlias(QFileInfo(batchRoot_)) ||
                            (!emptyFolder(batchRoot_) && !(managed_ && mergeConfirmed_ &&
                                mergePaths_.contains(QStringLiteral("/"))))))))
            return tr("The local root changed before synchronization could start.");
        return {};
    }

    static bool emptyFolder(const QString& path)
    {
        return QDir(path).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    }

    QString validateWholeLibrary() const
    {
        QList<ActiveFolder> folders;
        bool wholeLibrary = false;
        if (!readState(folders, wholeLibrary))
            return tr("Cannot verify current sync state. Reconnect and try again.");
        if (wholeLibrary || !folders.isEmpty())
            return tr("This library already has synchronization configured. Use Manage to review its sync settings.");
        return {};
    }

    void startWholeLibrary()
    {
        if (!managed_)
            status_->setText(tr("Preparing whole-library synchronization…"));
        auto* request = new DownloadRepoRequest(account_, repo_.id, repo_.readonly);
        request->setParent(this);
        connect(request, &SeafileApiRequest::failed, this, [this, request](const ApiError& error) {
            request->deleteLater();
            finishBatch(tr("Could not prepare whole-library synchronization: %1").arg(error.toString()));
        });
        connect(request, &DownloadRepoRequest::success, this, [this, request](const RepoDownloadInfo& info) {
            request->deleteLater();
            QString error = info.repo_id == repo_.id ? validateWholeLibrary() : tr("The server returned a different library.");
            if (error.isEmpty())
                error = validateRoot(true, true);
            if (!error.isEmpty() || !queueClone(repo_, info, batchRoot_, &error)) {
                finishBatch(tr("Could not queue whole-library synchronization: %1").arg(error));
                return;
            }
            queuedWholeLibrary_ = true;
            RepoService::instance()->refresh(true);
            completeBatch();
        });
        request->send();
    }

    bool queueClone(const ServerRepo& repo, const RepoDownloadInfo& info, const QString& target, QString* error) const
    {
        return seafApplet->rpcClient()->cloneRepo(info.repo_id, info.repo_version, repo.name, target,
            info.token, repo.encrypted ? password_ : QString(), info.magic, info.email, info.random_key,
            info.enc_version, info.more_info, error) >= 0;
    }

    QString checkPaths(const QStringList& paths, const QString& virtualId = QString()) const
    {
        QList<ActiveFolder> folders;
        bool wholeLibrary = false;
        if (!readState(folders, wholeLibrary))
            return tr("Cannot verify current sync state. Reconnect and try again.");
        if (wholeLibrary)
            return tr("Stop the whole-library sync or cancel its download before adding subfolders.");
        if (!folders.isEmpty()) {
            const QString savedRoot = RepoService::instance()->selectiveSyncRoot(account_, repo_.id);
            if (savedRoot.isEmpty() || !SyncPaths::same(savedRoot, batchRoot_))
                return tr("The active synchronization destination cannot be changed. Stop existing folder syncs first.");
        }
        for (int i = 0; i < paths.size(); ++i) {
            const QString& path = paths.at(i);
            for (const auto& folder : folders) {
                if (folder.id == virtualId || overlapsServerPath(path, folder.path))
                    return tr("%1 overlaps the existing sync for %2. Stop that sync or choose a different folder.")
                        .arg(path, folder.path);
            }
            for (int j = 0; j < i; ++j) {
                if (overlapsServerPath(path, paths.at(j)))
                    return tr("Choose either %1 or %2. Those selections overlap.").arg(path, paths.at(j));
            }
        }
        return {};
    }

    QString validateBatch(const QStringList& paths) const
    {
        if (paths.isEmpty())
            return {};
        const bool entire = paths == QStringList{"/"};
        if (repo_.encrypted && password_.isEmpty())
            return tr("Unlock this library before starting synchronization.");
        if (!entire && account_.serverInfo.majorVersion != 0 && !account_.isAtLeastVersion(4, 1, 0))
            return tr("This server supports whole-library synchronization only.");
        QString error = entire ? validateWholeLibrary() : checkPaths(paths);
        if (error.isEmpty())
            error = validateRoot(entire);
        if (!error.isEmpty())
            return error;
        QMap<QString, QString> localNames;
        for (const QString& path : entire ? QStringList{} : paths) {
            QString prefix;
            for (const QString& component : path.mid(1).split('/')) {
                prefix += '/' + component;
#ifdef Q_OS_WIN
                const QString key = prefix.toCaseFolded();
#else
                const QString key = prefix;
#endif
                if (localNames.contains(key) && localNames.value(key) != prefix)
                    return tr("%1 and %2 conflict on this filesystem.").arg(prefix, localNames.value(key));
                localNames.insert(key, prefix);
            }
            const QString conflict = validateTarget(path);
            if (!conflict.isEmpty())
                return conflict;
        }
        return {};
    }

    void startBatch()
    {
        const QStringList paths = checkedPaths();
        if (!stateAvailable_ || busy_ || paths.isEmpty())
            return;
        batchRoot_ = SyncPaths::resolved(QDir::fromNativeSeparators(localRoot_->text()));
        const QString error = validateBatch(paths);
        if (!error.isEmpty()) {
            finishBatch(error);
            return;
        }
        startPreparedBatch(paths);
    }

    void startPreparedBatch(const QStringList& paths)
    {
        pending_ = paths;
        batchQueued_ = 0;
        busy_ = true;
        if (!managed_) {
            tree_->setEnabled(false);
            browse_->setEnabled(false);
            localRoot_->setEnabled(false);
            updateButtons();
        }
        if (paths == QStringList{"/"})
            startWholeLibrary();
        else
            startNext();
    }

    void startNext()
    {
        if (pending_.isEmpty()) {
            completeBatch();
            return;
        }
        const QString path = pending_.takeFirst();
        const QString error = checkPaths({path});
        if (!error.isEmpty()) {
            finishBatch(error);
            return;
        }
        if (!managed_)
            status_->setText(tr("Preparing %1…").arg(path));
        auto* request = new CreateSubrepoRequest(account_, path.section('/', -1), repo_.id, path, password_);
        request->setParent(this);
        connect(request, &SeafileApiRequest::failed, this, [this, request, path](const ApiError& failure) {
            request->deleteLater();
            finishBatch(tr("Could not prepare %1: %2").arg(path, failure.toString()));
        });
        connect(request, &CreateSubrepoRequest::success, this, [this, request, path](const QString& id) {
            request->deleteLater();
            if (QUuid(id).isNull() || QUuid(id) == QUuid(repo_.id) || !currentAccountMatches()) {
                finishBatch(tr("The server response or current account could not be verified."));
                return;
            }
            auto* details = new GetRepoRequest(account_, id);
            details->setParent(this);
            connect(details, &SeafileApiRequest::failed, this, [this, details, path](const ApiError& failure) {
                details->deleteLater();
                finishBatch(tr("Could not load sync details for %1: %2").arg(path, failure.toString()));
            });
            connect(details, &GetRepoRequest::success, this, [this, details, path, id](const ServerRepo& result) {
                details->deleteLater();
                if (result.id != id || result.name.isEmpty()) {
                    finishBatch(tr("The server returned invalid sync details for %1.").arg(path));
                    return;
                }
                fetchDownloadInfo(result, path);
            });
            details->send();
        });
        request->send();
    }

    void fetchDownloadInfo(ServerRepo folder, const QString& path)
    {
        const QString error = checkPaths({path}, folder.id);
        if (!error.isEmpty()) {
            finishBatch(error);
            return;
        }
        folder.parent_repo_id = repo_.id;
        folder.parent_path = path;
        auto* request = new DownloadRepoRequest(account_, folder.id, folder.readonly);
        request->setParent(this);
        connect(request, &SeafileApiRequest::failed, this, [this, request, path](const ApiError& failure) {
            request->deleteLater();
            finishBatch(tr("Could not get download information for %1: %2").arg(path, failure.toString()));
        });
        connect(request, &DownloadRepoRequest::success, this, [this, request, folder, path](const RepoDownloadInfo& info) {
            request->deleteLater();
            queueFolder(folder, path, info);
        });
        request->send();
    }

    void queueFolder(const ServerRepo& folder, const QString& path, const RepoDownloadInfo& info)
    {
        if (info.repo_id != folder.id) {
            finishBatch(tr("The server returned a different library for %1.").arg(path));
            return;
        }
        QString error = checkPaths({path}, folder.id);
        if (!error.isEmpty()) {
            finishBatch(error);
            return;
        }
        error = validateTarget(path, folder.id);
        if (!error.isEmpty()) {
            finishBatch(error);
            return;
        }
        const QString target = localTarget(path);
        auto* service = RepoService::instance();
        if (!service->rememberSelectiveSyncRoot(account_, repo_, batchRoot_) ||
            !service->rememberSyncedSubfolder(account_, folder)) {
            finishBatch(tr("Could not save the local root or folder mapping. %1 was not queued.").arg(path));
            return;
        }
        error = validateTarget(path, folder.id, true);
        if (!error.isEmpty()) {
            finishBatch(error);
            return;
        }
        if (!emptyFolder(target) && !(managed_ && mergeConfirmed_ && mergePaths_.contains(path))) {
            finishBatch(tr("Files appeared in %1 before sync started. The folder was preserved.").arg(QDir::toNativeSeparators(target)));
            return;
        }
        if (!queueClone(folder, info, target, &error)) {
            finishBatch(tr("Could not queue %1. The new folder was kept at %2.\n%3")
                            .arg(path, QDir::toNativeSeparators(target), error));
            return;
        }
        queuedFolders_ = true;
        ++batchQueued_;
        selectedPaths_.remove(path);
        service->refresh(true);
#ifdef Q_OS_WIN
        service->refreshExplorerNavigation();
#endif
        if (!managed_)
            refreshState();
        startNext();
    }

    void finishBatch(const QString& message = QString())
    {
        if (managed_) {
            if (completion_)
                completion_(message);
            return;
        }
        const int queued = batchQueued_;
        batchQueued_ = 0;
        pending_.clear();
        busy_ = false;
        tree_->setEnabled(true);

        localRoot_->setEnabled(true);
        refreshState();
        if (queued > 0) {
            const QString summary = tr("%n folder(s) queued for synchronization.", nullptr, queued);
            status_->setText(message.isEmpty() ? summary : summary + '\n' + message);
        } else if (!message.isEmpty()) {
            status_->setText(message);
        }
    }

    void completeBatch()
    {
        if (completion_)
            completion_(QString());
        else
            accept();
    }

    void stopSync()
    {
        const auto* item = active_->currentItem();
        if (!item)
            return;
        const QString id = item->data(0, RepoIdRole).toString();
        const QString question = tr("Stop syncing %1? Existing local and server files will be kept.").arg(item->text(0));
        QMessageBox confirm(QMessageBox::Question, tr("Stop folder sync"), question,
                            QMessageBox::Yes | QMessageBox::Cancel, this);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setDefaultButton(QMessageBox::Cancel);
        if (confirm.exec() != QMessageBox::Yes)
            return;
        QList<ActiveFolder> folders;
        bool wholeLibrary = false;
        if (readState(folders, wholeLibrary)) {
            for (const auto& folder : folders) {
                if (folder.id != id)
                    continue;
                auto* rpc = seafApplet->rpcClient();
                QString error;
                const int result = folder.pending ? rpc->cancelCloneTask(id, &error) : rpc->unsync(id);
                if (result >= 0) {
                    RepoService::instance()->refresh(true);
                    refreshState();
                    if (folder.pending)
                        status_->setText(tr("Cancellation requested. Refresh to check its status."));
                    return;
                }
                break;
            }
        }
        QMessageBox::warning(this, tr("Stop folder sync"), tr("Could not stop this folder sync. Refresh and try again."));
    }

    const Account account_;
    const ServerRepo repo_;
    QString password_;
    const bool setup_;
    const bool managed_;
    QSet<QString> preflightReplacing_;
    QSet<QString> mergePaths_;
    bool mergeConfirmed_ = false;
    std::function<void(const QString&)> completion_;
    QTreeWidget *tree_ = nullptr, *active_ = nullptr;
    QTreeWidgetItem* root_ = nullptr;
    QLabel *treeMessage_ = nullptr, *status_ = nullptr;
    QLabel* selectionNote_ = nullptr;
    QPlainTextEdit* preview_ = nullptr;
    QPushButton *start_ = nullptr, *stop_ = nullptr;
    QLineEdit* localRoot_ = nullptr;
    QPushButton* browse_ = nullptr;
    QString batchRoot_;
    QStringList pending_;
    QSet<QString> selectedPaths_;
    QList<ActiveFolder> activeFolders_;
    int batchQueued_ = 0;
    bool queuedFolders_ = false;
    bool queuedWholeLibrary_ = false;
    bool busy_ = false;
    bool stateAvailable_ = false;
    bool wholeLibrary_ = false;
};

QIcon managerIcon(const QColor& color, bool folder)
{
    QPixmap pixmap(36, 36);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    if (folder) {
        painter.drawRoundedRect(QRectF(1, 6, 16, 10), 2, 2);
        painter.drawRoundedRect(QRectF(1, 3, 8, 6), 2, 2);
    } else {
        painter.drawEllipse(QRectF(5, 5, 8, 8));
    }
    return QIcon(pixmap);
}

class SyncCheckDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        return QStyledItemDelegate::sizeHint(option, index).expandedTo(QSize(0, 31));
    }

    bool editorEvent(QEvent* event, QAbstractItemModel* model,
                     const QStyleOptionViewItem& option, const QModelIndex& index) override
    {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
            if (!index.data(Qt::CheckStateRole).isValid() ||
                !indicatorRect(option, index).contains(static_cast<QMouseEvent*>(event)->pos()))
                return false;
            break;
        default:
            break;
        }
        return QStyledItemDelegate::editorEvent(event, model, option, index);
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyledItemDelegate::paint(painter, option, index);
#ifdef Q_OS_WIN
        if (!SecondaryTheme::enabled())
            return;
#endif
        if (!index.data(Qt::CheckStateRole).isValid())
            return;
        QStyleOptionViewItem styled(option);
        initStyleOption(&styled, index);
        const QRect rect = indicatorRect(option, index);
        if (rect.isEmpty())
            return;
        painter->save();
        painter->fillRect(rect, styled.palette.color(styled.state & QStyle::State_Selected
                          ? QPalette::Highlight : QPalette::Base));
        painter->setRenderHint(QPainter::Antialiasing);
        const QRectF box = QRectF(rect).adjusted(0.8, 0.8, -0.8, -0.8);
        painter->setPen(QPen(QColor("#89E2CC"), 1.3));
        painter->setBrush(styled.checkState == Qt::Unchecked ? QColor("#20232A") : QColor("#89E2CC"));
        painter->drawRoundedRect(box, 2.5, 2.5);
        painter->setPen(QPen(QColor("#142627"), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const auto point = [&box](qreal x, qreal y) { return QPointF(box.x() + box.width()*x, box.y() + box.height()*y); };
        if (styled.checkState == Qt::PartiallyChecked)
            painter->drawLine(point(.25, .5), point(.75, .5));
        else if (styled.checkState == Qt::Checked) {
            const QPointF tick[] = {point(.22,.52), point(.42,.71), point(.79,.31)};
            painter->drawPolyline(tick, 3);
        }
        painter->restore();
    }

private:
    QRect indicatorRect(const QStyleOptionViewItem& option, const QModelIndex& index) const
    {
        QStyleOptionViewItem styled(option);
        initStyleOption(&styled, index);
        const QStyle* style = styled.widget ? styled.widget->style() : QApplication::style();
        return style->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &styled, styled.widget);
    }
};

class SyncManager : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(SyncManager)
    enum Column { NameColumn, StatusColumn, SizeColumn, DestinationColumn };

public:
    SyncManager(const Account& account, QWidget* parent, const ServerRepo* preferred, bool firstLogin,
                const QString& parentFolder)
        : QDialog(parent), account_(account), preferred_(preferred ? preferred->id : QString()),
          parentFolder_(parentFolder), setup_(firstLogin),
          folderIcon_(managerIcon(QColor("#F1B875"), true)), syncIcon_(managerIcon(QColor("#89E2CC"), false))
    {
        setWindowTitle(firstLogin ? tr("Set up synchronization") : tr("Manage synchronization"));
        resize(816, 564);
        setSizeGripEnabled(true);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(16, 16, 16, 16);
        layout->setSpacing(8);

        auto* tools = new QHBoxLayout;
        search_ = new QLineEdit;
        search_->setPlaceholderText(tr("Find a library"));
        search_->setAccessibleName(tr("Filter libraries by name"));
        search_->setClearButtonEnabled(true);
        selectAll_ = new QPushButton(tr("Select all"));
        deselectAll_ = new QPushButton(tr("Deselect all"));
        for (auto* button : {selectAll_, deselectAll_}) {
            button->setAutoDefault(false);
            button->setToolTip(tr("Applies to visible, eligible libraries without existing sync jobs."));
        }
        tools->addWidget(search_, 1);
        tools->addWidget(selectAll_);
        tools->addWidget(deselectAll_);
        layout->addLayout(tools);
        connect(search_, &QLineEdit::textChanged, this, [this] { filterLibraries(); });
        connect(selectAll_, &QPushButton::clicked, this, [this] { selectVisible(true); });
        connect(deselectAll_, &QPushButton::clicked, this, [this] { selectVisible(false); });
        tree_ = new QTreeWidget;
        tree_->setObjectName("syncManagerTree");
        tree_->setAccessibleName(tr("Libraries and folders to synchronize"));
        tree_->setHeaderLabels({tr("Library or folder"), tr("Status"), tr("Size"), tr("Local destination")});
        tree_->header()->setStretchLastSection(false);
        tree_->header()->setSectionResizeMode(NameColumn, QHeaderView::Stretch);
        tree_->setColumnWidth(StatusColumn, 150);
        tree_->setColumnWidth(SizeColumn, 90);
        tree_->setColumnWidth(DestinationColumn, 235);
        tree_->setUniformRowHeights(true);
        tree_->setIconSize(QSize(18, 18));
        tree_->setItemDelegateForColumn(NameColumn, new SyncCheckDelegate(tree_));
        layout->addWidget(tree_, 1);

        auto* row = new QHBoxLayout;
        destinationLabel_ = new QLabel;
        destinationLabel_->setTextFormat(Qt::PlainText);
        destinationLabel_->setWordWrap(true);
        destinationLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        destination_ = new QLineEdit;
        destinationLabel_->setBuddy(destination_);
        browse_ = new QPushButton(tr("Browse…"));
        browse_->setAutoDefault(false);
        layout->addWidget(destinationLabel_);
        row->addWidget(destination_, 1);
        row->addWidget(browse_);
        layout->addLayout(row);

        passwordRow_ = new QWidget;
        auto* unlockLayout = new QHBoxLayout(passwordRow_);
        unlockLayout->setContentsMargins(0,0,0,0);
        auto* passwordLabel = new QLabel(tr("Library password"));
        password_ = new QLineEdit;
        password_->setEchoMode(QLineEdit::Password);
        passwordLabel->setBuddy(password_);
        unlock_ = new QPushButton(tr("Unlock"));
        unlock_->setAutoDefault(false);
        unlockLayout->addWidget(passwordLabel);
        unlockLayout->addWidget(password_, 1);
        unlockLayout->addWidget(unlock_);
        layout->addWidget(passwordRow_);

        estimate_ = new QLabel;
        estimate_->setTextFormat(Qt::PlainText);
        estimate_->setWordWrap(true);
        estimate_->setToolTip(tr("New whole-library content uses server sizes. Partial selections, existing data and temporary space can change disk requirements."));
        layout->addWidget(estimate_);
        message_ = new QLabel(tr("Loading libraries…"));
        message_->setTextFormat(Qt::PlainText);
        message_->setWordWrap(true);
        layout->addWidget(message_);
        buttons_ = new QDialogButtonBox(QDialogButtonBox::Cancel);
        buttons_->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
        save_ = buttons_->addButton(firstLogin ? tr("Review and sync…") : tr("Review changes…"), QDialogButtonBox::AcceptRole);
        save_->setProperty("primaryAction", true);
        save_->setAutoDefault(false);
        connect(destination_, &QLineEdit::editingFinished, this, [this] { updateFreeSpace(); });
        layout->addWidget(buttons_);

        connect(tree_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) { loadFolders(item); });
        connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
            if (column == NameColumn && item->data(NameColumn, DisplayCheckRole).isValid() &&
                item->checkState(NameColumn) != item->data(NameColumn, DisplayCheckRole).toInt())
                select(item);
        });
        connect(tree_, &QTreeWidget::currentItemChanged, this, [this] { updateEditor(); });
        connect(destination_, &QLineEdit::textEdited, this, [this](const QString& value) {
            if (auto* library = libraryFor(tree_->currentItem())) {
                freeSpace_.clear();
                freeSpacePath_.clear();
                library->destination = QDir::fromNativeSeparators(value);
                render(*library);
                updateButtons();
            }
        });
        connect(browse_, &QPushButton::clicked, this, [this] {
            auto* library = libraryFor(tree_->currentItem());
            if (!library)
                return;
            const QString chosen = QFileDialog::getExistingDirectory(this, tr("Choose the library destination"),
                QFileInfo(library->destination).isDir() ? library->destination : CloudFolder::defaultSyncParent());
            if (!chosen.isEmpty()) {
                library->destination = chosen;
                render(*library);
                updateEditor();
            }
        });
        connect(unlock_, &QPushButton::clicked, this, [this] { unlockLibrary(); });
        connect(buttons_, &QDialogButtonBox::accepted, this, [this] { save(); });
        connect(buttons_, &QDialogButtonBox::rejected, this, &SyncManager::reject);
        updateEditor();
        loadLibraries(firstLogin);
    }

    void reject() override
    {
        if (!applying_)
            QDialog::reject();
    }

protected:
    void closeEvent(QCloseEvent* event) override
    {
        if (applying_)
            event->ignore();
        else
            QDialog::closeEvent(event);
    }

private:
    struct Library {
        ServerRepo repo;
        QTreeWidgetItem* root = nullptr;
        QList<SyncJob> actual;
        QSet<QString> desired;
        QString destination;
        QString password;
        bool blocked = false;
        bool defaultEligible = false;
    };
    struct Plan {
        QString id;
        QStringList additions;
        QList<SyncJob> removals;
        SelectiveSyncDialog* worker = nullptr;
        bool conversion = false;
    };

    static bool covers(const QString& parent, const QString& path)
    {
        return SyncSelection::covers(parent, path);
    }

    static QSet<QString> pathsOf(const QList<SyncJob>& jobs)
    {
        QSet<QString> paths;
        for (const auto& job : jobs)
            paths.insert(job.path);
        return paths;
    }

    static bool sameJobs(const QList<SyncJob>& first, const QList<SyncJob>& second)
    {
        if (first.size() != second.size())
            return false;
        for (const auto& job : first) {
            const auto match = [&job](const SyncJob& other) {
                return job.id == other.id && job.path == other.path && job.worktree == other.worktree;
            };
            if (std::none_of(second.cbegin(), second.cend(), match))
                return false;
        }
        return true;
    }

    Library* libraryFor(QTreeWidgetItem* item)
    {
        if (!item)
            return nullptr;
        while (item->parent())
            item = item->parent();
        const auto found = libraries_.find(item->data(0, RepoIdRole).toString());
        return found == libraries_.end() ? nullptr : &found.value();
    }

    bool currentJobs(const Library& library, QList<SyncJob>& jobs) const
    {
        std::vector<LocalRepo> repos;
        std::vector<CloneTask> tasks;
        return readNativeSyncState(account_, repos, tasks) &&
            jobsForLibrary(account_, library.repo.id, repos, tasks, jobs);
    }

    QString disconnectError(const SyncJob& job) const
    {
        // Clone task RPC records have no account owner. Leave cancellation of
        // these tasks to the existing explicit download-cancellation workflow.
        if (job.pending)
            return tr("Use Advanced synchronization to cancel a queued download, or wait for it to finish.");
        auto* rpc = seafApplet->rpcClient();
        QString url, email;
        if (rpc->getRepoProperty(job.id, "server-url", &url) < 0 ||
            rpc->getRepoProperty(job.id, "email", &email) < 0 || email.isEmpty())
            return tr("The daemon could not verify who owns this sync job.");
        const QUrl server(url);
        const QUrl origin = account_.serverUrl;
        const auto port = [](const QUrl& address) {
            return address.port(address.scheme() == "https" ? 443 : 80);
        };
        if (server.host().isEmpty() || server.host() != origin.host() ||
            server.scheme() != origin.scheme() || port(server) != port(origin) ||
            (!origin.path().isEmpty() && origin.path() != "/") ||
            (email != account_.username && email != account_.accountInfo.email))
            return tr("This sync job could not be verified as belonging to the current account.");
        return {};
    }

    void loadLibraries(bool firstLogin)
    {
        auto* request = new ListReposRequest(account_);
        request->setParent(this);
        connect(request, &SeafileApiRequest::failed, this, [this, request](const ApiError& error) {
            request->deleteLater();
            message_->setText(tr("Could not load libraries: %1").arg(error.toString()));
        });
        connect(request, &ListReposRequest::success, this, [this, request, firstLogin](const std::vector<ServerRepo>& repos) {
            request->deleteLater();
            std::vector<LocalRepo> local;
            std::vector<CloneTask> tasks;
            if (!readNativeSyncState(account_, local, tasks)) {
                message_->setText(tr("Cannot verify the local synchronization state. Reconnect and reopen Manage."));
                return;
            }
            for (const auto& repo : repos) {
                if (!repo.isValid() || repo.isSubfolder() || libraries_.contains(repo.id))
                    continue;
                Library library;
                library.repo = repo;
                if (!jobsForLibrary(account_, repo.id, local, tasks, library.actual)) {
                    tree_->clear();
                    libraries_.clear();
                    message_->setText(tr("Cannot read saved folder mappings. No changes can be applied."));
                    return;
                }
                // Saved destinations alone do not select a library. Only live
                // daemon jobs seed the desired scope, including queued clones.
                library.desired = pathsOf(library.actual);
                for (const auto& job : library.actual) {
                    if (job.path != "/") {
                        internalIds_.insert(job.id);
                    } else if (firstLogin && !disconnectError(job).isEmpty()) {
                        // A whole-library job is keyed by repo ID in the daemon.
                        // During account setup, leave any unverified job alone.
                        library.blocked = true;
                    }
                }
                library.destination = RepoService::instance()->selectiveSyncRoot(account_, repo.id);
                for (const auto& job : library.actual)
                    if (job.path == "/")
                        library.destination = job.worktree;
                if (library.actual.isEmpty() && library.destination.isEmpty() && SyncPaths::validFolderName(repo.name))
                    library.destination = QDir(parentFolder_).filePath(repo.name);
                libraries_.insert(repo.id, library);
            }
            // A collision needs an explicit destination decision. Never
            // preselect either side of a case-insensitive name collision.
            QHash<QString, int> destinations;
            for (const auto& library : std::as_const(libraries_))
                ++destinations[library.destination.toCaseFolded()];

            for (auto it = libraries_.begin(); it != libraries_.end();) {
                if (internalIds_.contains(it.key())) {
                    it = libraries_.erase(it);
                    continue;
                }
                it->root = new QTreeWidgetItem(tree_, {it->repo.name});
                it->root->setIcon(0, folderIcon_);
                it->root->setData(0, RepoIdRole, it.key());
                it->root->setData(0, PathRole, "/");
                it->root->setText(SizeColumn, it->repo.size >= 0 ? readableFileSize(it->repo.size) : QStringLiteral("—"));
                it->root->setTextAlignment(SizeColumn, Qt::AlignRight | Qt::AlignVCenter);
                if (it->repo.size < 0)
                    it->root->setToolTip(SizeColumn, tr("Library size unavailable"));
                if (it->blocked) {
                    it->root->setText(StatusColumn, tr("In use"));
                    it->root->setToolTip(StatusColumn, tr("An existing sync job could not be verified for this account."));
                    it->root->setCheckState(NameColumn, Qt::Unchecked);
                    it->root->setFlags(it->root->flags() & ~Qt::ItemIsUserCheckable);
                    ++it;
                    continue;
                }
                const bool wholeOnly = it->repo.isVirtual() ||
                    (account_.serverInfo.majorVersion != 0 && !account_.isAtLeastVersion(4, 1, 0));
                if (!wholeOnly)
                    it->root->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
                if (it->actual.isEmpty()) {
                    const QString expected = QDir(parentFolder_).filePath(it->repo.name);
                    it->defaultEligible = SyncSelection::canPreselect(
                        it->repo.permission, it->repo.encrypted,
                        SyncPaths::validFolderName(it->repo.name) && it->destination == expected,
                        destinations.value(it->destination.toCaseFolded()) == 1) &&
                        !SyncPaths::occupied(it->destination);
                    if (firstLogin && it->defaultEligible)
                        it->desired.insert(QStringLiteral("/"));
                }
                for (const auto& job : it->actual) {
                    if (job.path == "/")
                        continue;
                    QTreeWidgetItem* parent = it->root;
                    QString path;
                    for (const auto& component : job.path.mid(1).split('/')) {
                        path += '/' + component;
                        parent = childFolder(parent, component, path);
                    }
                }
                render(it.value());
                ++it;
            }
            tree_->sortItems(0, Qt::AscendingOrder);
            if (libraries_.contains(preferred_)) {
                tree_->setCurrentItem(libraries_.value(preferred_).root);
                tree_->scrollToItem(tree_->currentItem());
            } else if (tree_->topLevelItemCount()) {
                tree_->setCurrentItem(tree_->topLevelItem(0));
            }
            filterLibraries();
            message_->setText(libraries_.isEmpty() ? tr("No libraries are available.")
                : tr("Partly checked folders skip files directly inside them. Check the parent to include those files. Bulk actions leave linked libraries unchanged."));
            updateEditor();
        });
        request->send();
    }

    QTreeWidgetItem* childFolder(QTreeWidgetItem* parent, const QString& name, const QString& path)
    {
        for (int i = 0; i < parent->childCount(); ++i)
            if (parent->child(i)->data(0, PathRole).toString() == path)
                return parent->child(i);
        auto* child = new QTreeWidgetItem(parent, {name});
        child->setIcon(0, folderIcon_);
        child->setData(0, PathRole, path);
        child->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        return child;
    }

    void loadFolders(QTreeWidgetItem* item)
    {
        auto* library = libraryFor(item);
        if (!library || item->data(0, LoadedRole).toBool() || item->data(0, LoadingRole).toBool())
            return;
        if (library->repo.encrypted && library->password.isEmpty()) {
            tree_->setCurrentItem(item);
            if (item->childCount() == 0)
                item->setExpanded(false);
            message_->setText(tr("Unlock %1 to browse its folders.").arg(library->repo.name));
            return;
        }
        const QString id = library->repo.id;
        const QString path = item->data(0, PathRole).toString();
        item->setData(0, LoadingRole, true);
        auto* request = new GetDirentsRequest(account_, id, path);
        request->setParent(this);
        const auto failure = [this, request, item](const ApiError& error) {
            request->deleteLater();
            item->setData(0, LoadingRole, false);
            if (item->childCount() == 0)
                item->setExpanded(false);
            message_->setText(tr("Could not open this folder. Expand it again to retry. %1").arg(error.toString()));
        };
        connect(request, &SeafileApiRequest::failed, this, failure);
        connect(request, &GetDirentsRequest::failed, this, failure);
        connect(request, &GetDirentsRequest::success, this,
                [this, request, item, id, path](bool, const QList<SeafDirent>& entries, const QString&) {
            request->deleteLater();
            item->setData(0, LoadingRole, false);
            if (!AccountScope::matches(account_, seafApplet->accountManager()->currentAccount()))
                return;
            const QSignalBlocker blocker(tree_);
            item->setData(0, LoadedRole, true);
            QSet<QString> seen;
            int directFiles = 0;
            for (const auto& entry : entries) {
                if (entry.isFile())
                    ++directFiles;
                const QString& name = entry.name;
                if (!entry.isDir() || name.isEmpty() || name == "." || name == ".." ||
                    name.contains('/') || name.contains('\\') || name.contains(QChar::Null) || seen.contains(name))
                    continue;
                seen.insert(name);
                childFolder(item, name, (path == "/" ? path : path + '/') + name);
            }
            item->setData(0, DirectFilesRole, directFiles);
            item->sortChildren(0, Qt::AscendingOrder);
            item->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
            render(libraries_[id]);
        });
        request->send();
    }

    void unlockLibrary()
    {
        auto* library = libraryFor(tree_->currentItem());
        const QString password = password_->text().trimmed();
        if (!library || password.isEmpty() || unlocking_ ||
            !AccountScope::matches(account_, seafApplet->accountManager()->currentAccount()))
            return;
        const QString id = library->repo.id;
        auto* request = new SetRepoPasswordRequest(account_, id, password);
        request->setParent(this);
        unlocking_ = true;
        updateEditor();
        connect(request, &SeafileApiRequest::failed, this, [this, request](const ApiError& error) {
            request->deleteLater();
            unlocking_ = false;
            message_->setText(tr("Could not unlock the library: %1").arg(error.toString()));
            updateEditor();
        });
        connect(request, &SetRepoPasswordRequest::success, this, [this, request, id, password] {
            request->deleteLater();
            unlocking_ = false;
            if (AccountScope::matches(account_, seafApplet->accountManager()->currentAccount())) {
                auto& library = libraries_[id];
                library.password = password;
                library.root->setExpanded(true);
                loadFolders(library.root);
            }
            updateEditor();
        });
        request->send();
    }

    void render(Library& library)
    {
        const QSignalBlocker blocker(tree_);
        renderItem(library, library.root);
    }

    void renderItem(const Library& library, QTreeWidgetItem* item)
    {
        const QString path = item->data(0, PathRole).toString();
        bool checked = false, partial = false, inherited = false;
        for (const auto& desired : library.desired) {
            checked |= covers(desired, path);
            partial |= covers(path, desired);
            inherited |= desired != path && covers(desired, path);
        }
        const auto check = checked ? Qt::Checked : partial ? Qt::PartiallyChecked : Qt::Unchecked;
        auto flags = item->flags();
        flags.setFlag(Qt::ItemIsUserCheckable, !library.blocked && (!setup_ || library.actual.isEmpty()));
        item->setFlags(flags);
        item->setData(0, DisplayCheckRole, int(check));
        item->setCheckState(0, check);
        QString status;
        QString destination = path == "/" ? library.destination : QString();
        QIcon statusIcon;
        bool hasJob = false;
        bool hasLinkedFolder = false;
        for (const auto& job : library.actual) {
            if (path == "/" && job.path != "/" && job.available && library.desired.contains(job.path))
                hasLinkedFolder = true;
            if (covers(job.path, path)) {
                hasJob = true;
                if (job.path == path) {
                    const bool keeping = library.desired.contains(job.path);
                    status = keeping ? job.status : tr("Disconnect");
                    if (job.available && keeping)
                        statusIcon = syncIcon_;
                }
                if (!job.worktree.isEmpty()) {
                    destination = job.path == path ? job.worktree : QDir(job.worktree).filePath(
                        path.mid(job.path == "/" ? 1 : job.path.size() + 1));
                }
                break;
            }
        }
        if (checked && !hasJob && !inherited)
            status = tr("Will sync");
        else if (path == "/" && check == Qt::PartiallyChecked) {
            status = tr("Selected folders");
            if (hasLinkedFolder)
                statusIcon = syncIcon_;
        }
        if (destination.isEmpty() && checked && !library.destination.isEmpty())
            destination = QDir(library.destination).filePath(path.mid(1));
        if (path == "/" && status.isEmpty() && library.actual.isEmpty()) {
            if (library.repo.encrypted)
                status = library.password.isEmpty() ? tr("Locked") : tr("Unlocked");
            else if (!library.defaultEligible)
                status = tr("Review location");
            else if (library.repo.isVirtual())
                status = tr("Whole library only");
        }
        const int direct = item->data(0, DirectFilesRole).toInt();
        QString tip = status;
        if (direct > 0) {
            const QString detail = checked ? tr("%n direct file(s) included", nullptr, direct)
                                           : tr("%n direct file(s) skipped", nullptr, direct);
            if (check == Qt::PartiallyChecked && !hasJob)
                status = detail;
            tip = detail + tr(". Select this folder to include all its contents.");
        }
        item->setToolTip(NameColumn, item->text(NameColumn) + '\n' + tip);
        item->setToolTip(StatusColumn, tip);
        item->setIcon(StatusColumn, statusIcon);
        item->setText(StatusColumn, status);
        item->setText(DestinationColumn, QDir::toNativeSeparators(destination));
        item->setToolTip(DestinationColumn, item->text(DestinationColumn));
        for (int i = 0; i < item->childCount(); ++i)
            renderItem(library, item->child(i));
    }

    void select(QTreeWidgetItem* item)
    {
        auto* library = libraryFor(item);
        if (!library || library->blocked || applying_ || (setup_ && !library->actual.isEmpty()))
            return;
        const QString path = item->data(0, PathRole).toString();
        const bool checked = item->checkState(0) == Qt::Checked;
        QString ancestor;
        if (!checked) {
            bool scopeLoaded = true;
            for (auto* parent = item->parent(); parent; parent = parent->parent()) {
                scopeLoaded &= parent->data(NameColumn, LoadedRole).toBool();
                const QString parentPath = parent->data(NameColumn, PathRole).toString();
                if (!library->desired.contains(parentPath))
                    continue;
                if (!scopeLoaded) {
                    message_->setText(tr("Expand this folder and wait for its contents before changing the selection."));
                    render(*library);
                    return;
                }
                ancestor = parentPath;
                break;
            }
        }
        // Explicitly choosing all siblings must not subscribe the user to
        // files in the parent or to future siblings without their consent.
        SyncSelection::setScope(library->desired, path, checked, ancestor);
        if (!ancestor.isEmpty()) {
            for (auto* branch = item; branch->parent(); branch = branch->parent()) {
                auto* parent = branch->parent();
                for (int i = 0; i < parent->childCount(); ++i)
                    if (parent->child(i) != branch)
                        library->desired.insert(parent->child(i)->data(0, PathRole).toString());
                if (parent->data(0, PathRole).toString() == ancestor)
                    break;
            }
        }
        render(*library);
        updateButtons();
    }

    void updateEditor()
    {
        auto* library = libraryFor(tree_->currentItem());
        const bool available = library && !library->blocked;
        const bool editable = available && library->actual.isEmpty() && !applying_;
        destinationLabel_->setText(library ? tr("Local destination for %1").arg(library->repo.name)
                                           : tr("Local destination"));
        destination_->setAccessibleName(destinationLabel_->text());
        destination_->setText(available ? QDir::toNativeSeparators(library->destination) : QString());
        destination_->setPlaceholderText(library && library->blocked ? tr("Existing sync job in use") : QString());
        destination_->setReadOnly(!editable);
        browse_->setEnabled(editable);
        password_->clear();
        passwordRow_->setVisible(available && library->repo.encrypted && library->password.isEmpty());
        passwordRow_->setEnabled(!applying_ && !unlocking_);
        updateFreeSpace();
    }

    void filterLibraries()
    {
        const QString term = search_->text().trimmed();
        for (const auto& library : std::as_const(libraries_))
            if (library.root)
                library.root->setHidden(!library.repo.name.contains(term, Qt::CaseInsensitive));
        const auto* current = libraryFor(tree_->currentItem());
        if (!current || current->root->isHidden()) {
            QTreeWidgetItem* first = nullptr;
            for (int i = 0; i < tree_->topLevelItemCount() && !first; ++i)
                if (!tree_->topLevelItem(i)->isHidden())
                    first = tree_->topLevelItem(i);
            tree_->setCurrentItem(first);
        }
        updateButtons();
    }

    void selectVisible(bool checked)
    {
        if (applying_ || unlocking_)
            return;
        for (auto& library : libraries_) {
            if (library.blocked || library.root->isHidden() || !library.actual.isEmpty() ||
                (checked && !library.defaultEligible))
                continue;
            library.desired.clear();
            if (checked)
                library.desired.insert(QStringLiteral("/"));
            render(library);
        }
        updateButtons();
    }

    void updateFreeSpace()
    {
        const auto* library = libraryFor(tree_->currentItem());
        if (library && !library->blocked && freeSpacePath_ == library->destination &&
            freeSpaceAge_.isValid() && freeSpaceAge_.elapsed() < 30000) {
            updateButtons();
            return;
        }
        freeSpace_.clear();
        freeSpacePath_.clear();
        if (library && !library->blocked && QDir::isAbsolutePath(library->destination)) {
            const auto& path = library->destination;
#ifdef Q_OS_WIN
            if (utils::win::isNetworkDevice(path)) {
                updateButtons();
                return;
            }
#endif
            freeSpacePath_ = path;
            freeSpaceAge_.start();
            const QFileInfo target(path);
            const QStorageInfo volume(target.isDir() ? path : target.absolutePath());
            if (volume.isValid() && volume.isReady() && volume.bytesAvailable() >= 0)
                freeSpace_ = tr("%1 free on %2").arg(readableFileSize(volume.bytesAvailable()),
                                                    QDir::toNativeSeparators(volume.rootPath()));
        }
        updateButtons();
    }

    void updateButtons()
    {
        bool changed = false, canSelect = false, canClear = false;
        int selected = 0, hiddenChanges = 0;
        SyncSelection::Estimate total;
        for (const auto& library : std::as_const(libraries_)) {
            if (!library.root)
                continue;
            const auto previous = pathsOf(library.actual);
            const bool modified = previous != library.desired;
            changed |= modified;
            if (library.root->isHidden()) {
                if (modified)
                    ++hiddenChanges;
            } else if (!library.blocked && library.actual.isEmpty()) {
                canSelect |= library.defaultEligible && !library.desired.contains(QStringLiteral("/"));
                canClear |= !library.desired.isEmpty();
            }
            if (!library.desired.isEmpty() && !library.blocked)
                ++selected;
            if (modified && !(library.desired - previous).isEmpty())
                total.add(previous.isEmpty() && library.desired.contains(QStringLiteral("/"))
                          ? library.repo.size : -1);
        }
        QStringList parts;
        parts << tr("%1 of %2 libraries selected").arg(selected).arg(libraries_.size());
        if (total.known)
            parts << tr("Est. download %1").arg(readableFileSize(total.bytes));
        if (total.unknown)
            parts << tr("%n size(s) unknown", nullptr, total.unknown);
        if (!freeSpace_.isEmpty())
            parts << freeSpace_;
        if (hiddenChanges > 0)
            parts << tr("%n hidden change(s)", nullptr, hiddenChanges);
        estimate_->setText(parts.join(QStringLiteral("   ·   ")));
        selectAll_->setEnabled(canSelect && !applying_ && !unlocking_);
        deselectAll_->setEnabled(canClear && !applying_ && !unlocking_);
        search_->setEnabled(!applying_);
        save_->setEnabled(changed && !applying_ && !unlocking_);
        buttons_->button(QDialogButtonBox::Cancel)->setEnabled(!applying_);
    }

    void clearPlans()
    {
        for (const auto& plan : plans_)
            if (plan.worker)
                plan.worker->deleteLater();
        plans_.clear();
    }

    void save()
    {
        if (applying_ || unlocking_)
            return;
        clearPlans();
        QStringList reserved;
        QStringList roots;
        QStringList disconnecting;
        QStringList merging;
        for (auto it = libraries_.begin(); it != libraries_.end(); ++it) {
            const auto previous = pathsOf(it->actual);
            if (it->desired == previous)
                continue;
            QList<SyncJob> current;
            if (!currentJobs(it.value(), current) || !sameJobs(it->actual, current)) {
                applyFailed(tr("Sync jobs changed. Reopen Manage to review the current selections."));
                return;
            }
            Plan plan;
            plan.id = it.key();
            plan.additions = (it->desired - previous).values();
            plan.additions.sort();
            const QString destination = SyncPaths::resolved(it->destination);
            for (const auto& job : current)
                if (!it->desired.contains(job.path)) {
                    const QString error = disconnectError(job);
                    if (!error.isEmpty()) {
                        applyFailed(it->repo.name + '\n' + error);
                        return;
                    }
                    plan.removals.append(job);
                    disconnecting.append(it->repo.name + (job.path == "/" ? QString() : job.path));
                }
            for (const auto& path : plan.additions) {
                for (const auto& job : current) {
                    if (covers(path, job.path) || covers(job.path, path)) {
                        if (it->desired.contains(job.path)) {
                            applyFailed(tr("Overlapping retained sync jobs are not allowed."));
                            return;
                        }
                        plan.conversion = true;
                    }
                }
                if (it->repo.isVirtual() && path != "/") {
                    applyFailed(tr("Shared virtual libraries can only be synchronized as a whole."));
                    return;
                }
                const QString target = destination.isEmpty() ? destination :
                    path == "/" ? destination : QDir(destination).filePath(path.mid(1));
                for (const QString& previousTarget : reserved)
                    if (SyncPaths::overlaps(previousTarget, target)) {
                        applyFailed(tr("Selected destinations overlap: %1").arg(QDir::toNativeSeparators(target)));
                        return;
                    }
                reserved.append(target);
            }
            if (!plan.additions.isEmpty()) {
                for (auto other = libraries_.cbegin(); other != libraries_.cend(); ++other)
                    if (other.key() != it.key() && !other->actual.isEmpty() &&
                        SyncPaths::overlaps(SyncPaths::resolved(other->destination), destination)) {
                        applyFailed(tr("%1 overlaps the destination already used by %2.")
                                    .arg(QDir::toNativeSeparators(destination), other->repo.name));
                        return;
                    }
                for (const QString& root : roots)
                    if (SyncPaths::overlaps(root, destination)) {
                        applyFailed(tr("Choose separate local roots for each library. %1 overlaps another selection.")
                                    .arg(QDir::toNativeSeparators(destination)));
                        return;
                    }
                roots.append(destination);
                QSet<QString> replacing;
                if (plan.conversion) {
                    // Restrict the initial implementation to one complete scope replacement.
                    if (plan.removals.size() != current.size() || it->repo.encrypted ||
                        isLocalAlias(QFileInfo(it->destination))) {
                        applyFailed(tr("This scope change requires separate disconnection. No jobs were changed."));
                        return;
                    }
                    std::vector<LocalRepo> locals;
                    std::vector<CloneTask> tasks;
                    if (!readNativeSyncState(account_, locals, tasks)) {
                        applyFailed(tr("Cannot verify synchronization state."));
                        return;
                    }
                    for (const auto& job : plan.removals) {
                        const QString expected = job.path == "/" ? destination : QDir(destination).filePath(job.path.mid(1));
                        auto live = std::find_if(locals.begin(), locals.end(), [&job](const LocalRepo& repo) { return repo.id == job.id; });
                        if (live != locals.end())
                            seafApplet->rpcClient()->getSyncStatus(*live);
                        if (job.pending || !job.available || live == locals.cend() ||
                            live->sync_state != LocalRepo::SYNC_STATE_DONE ||
                            !SyncPaths::same(expected, SyncPaths::resolved(job.worktree)) ||
                            isLocalAlias(QFileInfo(job.worktree))) {
                            QStringList reasons;
if (job.pending)
    reasons << tr("Clone task still pending");
if (!job.available)
    reasons << tr("Job unavailable");
if (live == locals.cend())
    reasons << tr("Local repository not found");
else if (live->sync_state != LocalRepo::SYNC_STATE_DONE)
    reasons << tr("Sync state: %1 (%2), expected %3")
        .arg(live->sync_state_str)
        .arg(int(live->sync_state))
        .arg(int(LocalRepo::SYNC_STATE_DONE));
if (!SyncPaths::same(expected, SyncPaths::resolved(job.worktree)))
    reasons << tr("Destination mismatch: %1 vs %2")
        .arg(expected, SyncPaths::resolved(job.worktree));
if (isLocalAlias(QFileInfo(job.worktree)))
    reasons << tr("Destination is a symbolic link or junction");
applyFailed(tr("Conversion blocked:\n%1").arg(reasons.join("\n")));
                            return;
                        }
                        replacing.insert(job.id);
                    }
                }
                plan.worker = new SelectiveSyncDialog(account_, it->repo, true, this, true);
                const QString error = plan.worker->prepareManagedAdditions(it->destination, plan.additions, it->password, replacing);
                if (!error.isEmpty()) {
                    plan.worker->deleteLater();
                    applyFailed(it->repo.name + '\n' + error);
                    return;
                }
                merging.append(plan.worker->managedMergeDescriptions());
            }
            plans_.append(plan);
        }
        if (plans_.isEmpty())
            return;
        if (plans_.size() != 1 && std::any_of(plans_.cbegin(), plans_.cend(), [](const Plan& p) { return p.conversion; })) {
            applyFailed(tr("Save one library scope conversion at a time. No jobs were changed."));
            return;
        }
        {
            const bool conversion =
                plans_.size() == 1 && plans_.front().conversion;

            QStringList summary;
            QStringList details;

            summary << estimate_->text();
            if (setup_)
                summary << tr("Main synchronization folder: %1").arg(QDir::toNativeSeparators(parentFolder_));
            QStringList additions;
            bool partial = false;
            for (const auto& plan : std::as_const(plans_)) {
                const auto& library = libraries_.constFind(plan.id).value();
                for (const auto& path : plan.additions) {
                    partial |= path != "/";
                    const QString target = path == "/" ? library.destination
                        : QDir(library.destination).filePath(path.mid(1));
                    additions << library.repo.name + (path == "/" ? QString() : path)
                                 + QStringLiteral("  →  ") + QDir::toNativeSeparators(target);
                }
            }
            if (!additions.isEmpty()) {
                summary << tr("%n new sync job(s). Review destinations in Details.", nullptr, int(additions.size()));
                details << tr("New sync jobs:") << additions.join('\n');
                if (partial)
                    summary << tr("Files directly inside partly checked parents, including the library root, will be skipped. Future siblings will also be skipped.");
            }

            if (conversion) {
                const auto& plan = plans_.front();
                const auto& library = libraries_.constFind(plan.id).value();
                const auto previous = pathsOf(library.actual);

                summary << library.repo.name
                    << tr("Current mode: %1").arg(
                        previous.contains(QStringLiteral("/"))
                            ? tr("Whole library") : tr("Selected folders"))
                    << tr("New mode: %1").arg(
                        library.desired.contains(QStringLiteral("/"))
                            ? tr("Whole library") : tr("Selected folders"))
                    << tr("Destination: %1").arg(
                        QDir::toNativeSeparators(library.destination))
                    << QString()
                    << tr("Synchronization may be interrupted if a replacement fails. You can retry in Manage.");
            }

            if (!disconnecting.isEmpty()) {
                summary << tr("Disconnect %n existing sync job(s). Local and server files will be kept. Changes outside the new selection will no longer sync.", nullptr, int(disconnecting.size()));

                details << tr("Existing jobs to disconnect:")
                        << disconnecting.join('\n');
            }

            if (!merging.isEmpty()) {
                summary << QString()
                    << tr("Existing local files will be merged with server files. Local changes may be uploaded and conflicting versions may create conflict copies.")
                    << tr("Review the destinations before continuing.")
                    << QString()
                    << tr("%n local folder(s) will be merged. Check Details before continuing.", nullptr, int(merging.size()));
                details << tr("Merge these folders:") << merging.join('\n');
            }

            QMessageBox confirm(
                merging.isEmpty() ? QMessageBox::Question : QMessageBox::Warning,
                tr("Change synchronization"),
                conversion ? tr("Change synchronization scope?")
                           : tr("Apply synchronization changes?"),
                QMessageBox::Yes | QMessageBox::Cancel, this);

            confirm.setTextFormat(Qt::PlainText);
            confirm.setInformativeText(summary.join('\n'));

            if (!details.isEmpty())
                confirm.setDetailedText(details.join('\n'));

            confirm.button(QMessageBox::Yes)->setText(setup_ ? tr("Start sync") : tr("Apply changes"));
            confirm.setDefaultButton(QMessageBox::Cancel);
            confirm.setEscapeButton(QMessageBox::Cancel);

            if (confirm.exec() != QMessageBox::Yes) {
                clearPlans();
                return;
            }
        }
        for (const auto& plan : plans_) {
            const auto& library = libraries_.constFind(plan.id).value();
            QList<SyncJob> current;
            if (!currentJobs(library, current) || !sameJobs(library.actual, current)) {
                applyFailed(tr("Sync jobs changed before applying. Reopen Manage to review the current selections."));
                return;
            }
        }
#ifdef Q_OS_WIN
        if (setup_ && seafApplet->accountManager()->accounts().size() == 1) {
            QString error;
            if (!CloudFolder::saveInitialParent(parentFolder_, &error)) {
                applyFailed(error);
                return;
            }
        }
#endif
        applying_ = true;
        tree_->setEnabled(false);
        updateEditor();
        cursor_ = 0;
        applyNext();
    }

    void applyNext()
    {
        if (cursor_ >= plans_.size()) {
            for (const auto& plan : plans_) {
                auto& library = libraries_[plan.id];
                QList<SyncJob> current;
                if (!currentJobs(library, current)) {
                    applyFailed(tr("Could not verify pending disconnections. Reopen Manage to check the remaining jobs."));
                    return;
                }
                for (const auto& job : plan.removals) {
                    const auto found = std::find_if(current.cbegin(), current.cend(), [&job](const SyncJob& live) {
                        return live.id == job.id && live.path == job.path && live.worktree == job.worktree;
                    });
                    if (found == current.cend()) {
                        applyFailed(tr("A sync job changed before disconnecting. Reopen Manage to review it."));
                        return;
                    }
                    const QString error = disconnectError(*found);
                    if (!error.isEmpty()) {
                        applyFailed(error);
                        return;
                    }
                    if (seafApplet->rpcClient()->unsync(found->id) < 0) {
                        applyFailed(tr("Could not disconnect %1%2.").arg(library.repo.name, found->path));
                        return;
                    }
                }
            }
            RepoService::instance()->refresh(true);
            accept();
            return;
        }
        auto& plan = plans_[cursor_++];
        if (!plan.worker) {
            QTimer::singleShot(0, this, [this] { applyNext(); });
            return;
        }
        const auto& library = libraries_[plan.id];
        QList<SyncJob> current;
        if (!currentJobs(library, current) || !sameJobs(library.actual, current)) {
            applyFailed(tr("The synchronization state changed before applying %1.").arg(library.repo.name));
            return;
        }
        if (plan.conversion) {
            // Recheck ownership and live state immediately before each unsync.
            for (const auto& job : plan.removals) {
                std::vector<LocalRepo> locals;
                std::vector<CloneTask> tasks;
                if (!readNativeSyncState(account_, locals, tasks)) {
                    applyFailed(tr("Cannot verify outgoing job. Local files were kept."));
                    return;
                }
                auto live = std::find_if(locals.begin(), locals.end(), [&job](const LocalRepo& repo) { return repo.id == job.id && repo.worktree == job.worktree; });
                if (live == locals.end()) {
                    applyFailed(tr("Outgoing sync job could not be located."));
                    return;
                }

                seafApplet->rpcClient()->getSyncStatus(*live);

                if (live->sync_state != LocalRepo::SYNC_STATE_DONE ||
                    live->worktree_invalid || !live->auto_sync) {
                    applyFailed(tr("Outgoing job is not ready: %1 (%2).")
                        .arg(live->sync_state_str)
                        .arg(int(live->sync_state)));
                    return;
                }

                const QString ownershipError = disconnectError(job);
                if (!ownershipError.isEmpty()) {
                    applyFailed(ownershipError);
                    return;
                }

                if (seafApplet->rpcClient()->unsync(job.id) < 0) {
                    applyFailed(tr("Daemon refused to disconnect %1.").arg(job.path));
                    return;
                }
            }
            message_->setText(tr("Waiting for old sync jobs to disconnect…"));
            waitForConversionDisconnect(plan.id, 0);
            return;
        }
        submitPlan(plan);
    }

    void waitForConversionDisconnect(const QString& id, int attempt)
    {
        if (!applying_ || plans_.size() != 1 || plans_.front().id != id) return;
        auto& plan = plans_.front();
        auto& library = libraries_[id];
        QList<SyncJob> current;
        if (!currentJobs(library, current)) {
            applyFailed(tr("Cannot verify disconnection. Local files were kept; review Manage and retry."));
            return;
        }
        if (!current.isEmpty()) {
            if (attempt >= 40 || std::any_of(current.cbegin(), current.cend(), [&plan](const SyncJob& job) {
                return std::none_of(plan.removals.cbegin(), plan.removals.cend(), [&job](const SyncJob& old) {
                    return old.id == job.id && old.path == job.path && old.worktree == job.worktree && !job.pending;
                });
            })) {
                applyFailed(tr("Old jobs did not disconnect as expected. Local files were kept; review Manage and retry."));
                return;
            }
            QTimer::singleShot(250, this, [this, id, attempt] { waitForConversionDisconnect(id, attempt + 1); });
            return;
        }
        plan.removals.clear(); // Already disconnected; never unsync replacements.
        library.actual.clear();
        submitPlan(plan);
    }

    void submitPlan(const Plan& plan)
    {
        message_->setText(tr("Queuing %1…").arg(libraries_[plan.id].repo.name));
        plan.worker->submitManagedAdditions(plan.additions, true, [this](const QString& error) {
            if (!error.isEmpty())
                applyFailed(error);
            else
                QTimer::singleShot(0, this, [this] { applyNext(); });
        });
    }

    void applyFailed(const QString& error)
    {
        const bool attempted = applying_;
        applying_ = false;
        clearPlans();
        tree_->setEnabled(true);
        if (attempted) {
            for (auto& library : libraries_) {
                QList<SyncJob> current;
                if (currentJobs(library, current)) {
                    library.actual = current;
                    render(library);
                }
            }
            RepoService::instance()->refresh(true);
        }
        message_->setText(attempted ? error + '\n' + tr("Some changes may already have been applied. Review current jobs before retrying. Local files are not removed by the manager.") : error);
        updateEditor();
    }

    const Account account_;
    const QString preferred_;
    const QString parentFolder_;
    const bool setup_;
    QString freeSpace_, freeSpacePath_;
    QElapsedTimer freeSpaceAge_;
    const QIcon folderIcon_, syncIcon_;
    QMap<QString, Library> libraries_;
    QSet<QString> internalIds_;
    QList<Plan> plans_;
    QTreeWidget* tree_;
    QLineEdit *destination_, *password_, *search_;
    QWidget* passwordRow_;
    QPushButton *browse_, *unlock_, *save_, *selectAll_, *deselectAll_;
    QDialogButtonBox* buttons_;
    QLabel *destinationLabel_, *message_, *estimate_;
    int cursor_ = 0;
    bool applying_ = false;
    bool unlocking_ = false;
};
}

bool showSelectiveSyncDialog(const Account& account, const ServerRepo& repo, QWidget* parent)
{
    const Account current = seafApplet->accountManager()->currentAccount();
    if (current != account || current.token != account.token)
        return false;
    SelectiveSyncDialog dialog(account, repo, false, parent);
    dialog.exec();
    return dialog.queuedFolders();
}

LibrarySyncResult startLibrarySync(const Account& account, const ServerRepo& repo, QWidget* parent)
{
    if (!repo.isSubfolder() && !repo.isVirtual()) {
        const Account current = seafApplet->accountManager()->currentAccount();
        if (current != account || current.token != account.token)
            return LibrarySyncResult::Cancelled;
        SelectiveSyncDialog dialog(account, repo, true, parent);
        dialog.exec();
        if (dialog.queuedWholeLibrary())
            return LibrarySyncResult::EntireLibraryQueued;
        return dialog.queuedFolders() ? LibrarySyncResult::SelectedFoldersQueued : LibrarySyncResult::Cancelled;
    }

    DownloadRepoDialog dialog(account, repo, QString(), parent);
    return dialog.exec() == QDialog::Accepted ? LibrarySyncResult::EntireLibraryQueued : LibrarySyncResult::Cancelled;
}

void showSyncManager(const Account& account, QWidget* parent, const ServerRepo* preferred, bool firstLogin)
{
    if (!AccountScope::matches(account, seafApplet->accountManager()->currentAccount()))
        return;
    QString folder = CloudFolder::defaultSyncParent();
#ifdef Q_OS_WIN
    if (firstLogin) {
        // Configurator initializes private storage before login. This step
        // only stages a destination for the upcoming, user-approved jobs.
        if (account.hasDisableSyncWithAnyFolder())
            folder = seafApplet->configurator()->worktreeDir();
        else
            folder = QFileDialog::getExistingDirectory(parent,
                QObject::tr("Choose the main synchronization folder for new libraries"), folder);
        if (folder.isEmpty())
            return;
        QString error;
        if (!CloudFolder::validateRoot(folder, &error)) {
            QMessageBox::warning(parent, QObject::tr("Synchronization folder"), error);
            return;
        }
        folder = SyncPaths::resolved(folder);
        if (!AccountScope::matches(account, seafApplet->accountManager()->currentAccount()))
            return;
    }
#endif
    SyncManager dialog(account, parent, preferred, firstLogin, folder);
    dialog.exec();
}
