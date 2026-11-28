#include <QtGlobal>

#include <QtWidgets>
#include <QDirIterator>
#include <QTimer>

#include <jansson.h>

#include "utils/utils.h"
#include "seafile-applet.h"
#include "rpc/rpc-client.h"
#include "configurator.h"
#include "api/requests.h"
#include "api/api-error.h"
#include "api/server-repo.h"
#include "sync-destination.h"
#include "sync-paths.h"
#include "download-repo-dialog.h"
#include "cloud-folder.h"

#ifdef Q_OS_WIN32
#include "utils/utils-win.h"
#endif

DownloadRepoDialog::DownloadRepoDialog(const Account& account,
                                       const ServerRepo& repo,
                                       const QString& password,
                                       QWidget *parent)
    : QDialog(parent),
      repo_(repo),
      account_(account)
{
    setupUi(this);
    if (!repo.isSubfolder()) {
        setWindowTitle(tr("Sync library \"%1\"").arg(repo_.name));
    }
    else {
        setWindowTitle(tr("Sync folder \"%1\"").arg(repo.parent_path));
    }
    mDirectory->setAccessibleName(tr("Selected folder"));
    mDirectory->setReadOnly(true);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    setWindowIcon(QIcon(":/images/seafile.png"));

    mRepoIcon->setPixmap(repo.getPixmap());
    mRepoName->setText(repo_.name);
    mMergeHint->setTextFormat(Qt::PlainText);
    mMergeHint->setTextInteractionFlags(Qt::TextSelectableByMouse);
    mMergeHint->setWordWrap(true);

    if (repo_.encrypted) {
        if (!password.isEmpty()) {
            mPassword->setText(password);
            mPassword->setReadOnly(true);
        }
        mPassword->setVisible(true);
        mPasswordLabel->setVisible(true);
    } else {
        mPassword->setVisible(false);
        mPasswordLabel->setVisible(false);
    }

    int height = 290;
#if defined(Q_OS_MACOS)
    layout()->setContentsMargins(8, 9, 9, 5);
    layout()->setSpacing(6);
    verticalLayout_3->setSpacing(6);
#endif
    if (repo.encrypted) {
        height += 50;
    }
    setMinimumHeight(height);

    QString parentFolder = CloudFolder::defaultSyncParent();
    // Organization policies still override a user's preferred parent.
    if (account_.hasDisableSyncWithAnyFolder() &&
        !SyncPaths::contains(SyncPaths::resolved(seafApplet->configurator()->worktreeDir()),
                             SyncPaths::resolved(parentFolder)))
        parentFolder = seafApplet->configurator()->worktreeDir();
    setDirectoryText(parentFolder);

    connect(mSwitchModeHint, SIGNAL(linkActivated(const QString &)),
            this, SLOT(switchMode()));

    updateSyncMode();

    connect(mChooseDirBtn, SIGNAL(clicked()), this, SLOT(chooseDirAction()));
    connect(mOkBtn, SIGNAL(clicked()), this, SLOT(onOkBtnClicked()));

    QTimer::singleShot(1000, this, SLOT(startResync()));
}

void DownloadRepoDialog::startResync()
{
    if (!resync_mode_) {
        return;
    }
    onOkBtnClicked();
}

void DownloadRepoDialog::switchMode()
{
    const QString path = QDir::fromNativeSeparators(mDirectory->text());
    manual_merge_mode_ = !manual_merge_mode_;
    // Keep the picker on an existing directory when switching modes.
    if (manual_merge_mode_ && SyncPaths::validFolderName(repo_.name)) {
        const QString candidate = QDir(path).filePath(repo_.name);
        if (QFileInfo(candidate).isDir())
            setDirectoryText(candidate);
    } else if (!manual_merge_mode_ && QFileInfo(path).fileName() == repo_.name) {
        setDirectoryText(QFileInfo(path).absolutePath());
    }
    updateSyncMode();
}

void DownloadRepoDialog::updateSyncMode()
{
    const QString link = QStringLiteral("<a style=\"color:#FF9A2A\" href=\"#\">%1</a>");
    if (manual_merge_mode_) {
        mOperationText->setText(tr("Sync with this existing folder:"));
        mSwitchModeHint->setText(tr("or %1").arg(link.arg(tr("create a new sync folder"))));
    } else {
        mOperationText->setText(tr("Create the sync folder inside:"));
        mSwitchModeHint->setText(tr("or %1").arg(link.arg(tr("sync with an existing folder"))));
    }
    mSwitchToSyncFrame->setVisible(!account_.hasDisableSyncWithAnyFolder());
    updateDestinationPreview();
}

void DownloadRepoDialog::setDirectoryText(const QString& path)
{
    mDirectory->setText(QDir::toNativeSeparators(path));
    mDirectory->setToolTip(mDirectory->text());
    updateDestinationPreview();
}

void DownloadRepoDialog::updateDestinationPreview()
{
    const QString selected = SyncPaths::resolved(mDirectory->text());
    previewed_worktree_ = manual_merge_mode_ ? selected : SyncPaths::newWorktree(selected, repo_.name);
    const QString display = QDir::toNativeSeparators(previewed_worktree_);
    mMergeHint->setText(display.isEmpty() ? tr("No synchronization path is available for this selection.")
        : tr("Final synchronization path: %1").arg(display));
    mMergeHint->setToolTip(display);
}

void DownloadRepoDialog::chooseDirAction()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Please choose a folder"),
        mDirectory->text(), QFileDialog::ShowDirsOnly);
    if (!dir.isEmpty())
        setDirectoryText(dir);
}

bool DownloadRepoDialog::validateDestination(QString* worktree, QString* error) const
{
    const QString directory = SyncPaths::resolved(mDirectory->text());
    if (!SyncDestination::writableDirectory(directory)) {
        *error = tr("Choose an existing folder with permission to read and create files and subfolders.");
        return false;
    }

    if (manual_merge_mode_) {
        *worktree = directory;
    } else {
        if (!SyncPaths::validFolderName(repo_.name)) {
            *error = tr("The library name is invalid for a new local folder. Choose an existing empty folder if your account allows it.");
            return false;
        }
        *worktree = SyncPaths::newWorktree(directory, repo_.name);
        if (worktree->isEmpty()) {
            *error = tr("No unused library folder name is available here. Choose a different parent or select an existing folder.");
            return false;
        }
    }

    if (account_.hasDisableSyncWithAnyFolder() && !SyncPaths::same(original_worktree_, *worktree) &&
        !SyncPaths::contains(SyncPaths::resolved(seafApplet->configurator()->worktreeDir()), *worktree)) {
        *error = tr("Your organization requires new synchronization folders inside the %1 folder.").arg(getBrand());
        return false;
    }
    return SyncDestination::validateWorktree(*worktree, repo_.id, error);
}

bool DownloadRepoDialog::hasExistingContents(const QString& worktree) const
{
    QDirIterator contents(worktree, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    return contents.hasNext();
}

void DownloadRepoDialog::onOkBtnClicked()
{
    if (repo_.encrypted && mPassword->text().trimmed().isEmpty()) {
        seafApplet->warningBox(tr("Please enter the password"), this);
        setAllInputsEnabled(true);
        return;
    }

    QString error;
    if (!validateDestination(&submitted_worktree_, &error) ||
        !SyncPaths::same(previewed_worktree_, submitted_worktree_)) {
        if (error.isEmpty())
            error = tr("The destination changed. Review the synchronization path and try again.");
        seafApplet->warningBox(error, this);
        updateDestinationPreview();
        setAllInputsEnabled(true);
        return;
    }

    merge_confirmed_ = manual_merge_mode_ && SyncPaths::same(submitted_worktree_, original_worktree_);
    if (manual_merge_mode_ && !merge_confirmed_ && hasExistingContents(submitted_worktree_)) {
        QMessageBox confirm(QMessageBox::Warning, tr("Confirm merge"),
            tr("Seafile will merge the library with the existing files in %1. Continue?")
                .arg(QDir::toNativeSeparators(submitted_worktree_)),
            QMessageBox::Yes | QMessageBox::Cancel, this);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setDefaultButton(QMessageBox::Cancel);
        if (confirm.exec() != QMessageBox::Yes)
            return;
        merge_confirmed_ = true;
    }

#ifdef Q_OS_WIN32
    if (utils::win::isNetworkDevice(submitted_worktree_) &&
        !seafApplet->yesOrCancelBox(
            tr("File changes on network drives may not be synced automatically. You can set sync intervals to enable periodic sync. Do you want to sync with this folder?"),
            this, true)) {
        setAllInputsEnabled(true);
        return;
    }
#endif

    setAllInputsEnabled(false);

    DownloadRepoRequest* req = new DownloadRepoRequest(account_, repo_.id, repo_.readonly);
    req->setParent(this);
    connect(req, &DownloadRepoRequest::success, this, &DownloadRepoDialog::onDownloadRepoRequestSuccess);
    connect(req, &DownloadRepoRequest::failed, this, &DownloadRepoDialog::onDownloadRepoRequestFailed);
    req->send();
}

void DownloadRepoDialog::setAllInputsEnabled(bool enabled)
{
    mDirectory->setEnabled(enabled);
    mChooseDirBtn->setEnabled(enabled);
    mPassword->setEnabled(enabled);
    mOkBtn->setEnabled(enabled);
    mSwitchToSyncFrame->setEnabled(enabled);
}

void DownloadRepoDialog::onDownloadRepoRequestSuccess(const RepoDownloadInfo& info)
{
    QString worktree;
    QString error;
    if (!validateDestination(&worktree, &error) ||
        !SyncPaths::same(worktree, submitted_worktree_) ||
        (manual_merge_mode_ && !merge_confirmed_ && hasExistingContents(worktree))) {
        if (error.isEmpty())
            error = tr("The destination changed. Review the synchronization path and try again.");
        seafApplet->warningBox(error, this);
        updateDestinationPreview();
        setAllInputsEnabled(true);
        return;
    }

    // Claim the displayed path exclusively before handing it to the daemon.
    // A competing file or directory must never turn a new download into a merge.
    if (!manual_merge_mode_ && !QDir().mkdir(worktree)) {
        seafApplet->warningBox(tr("Could not create a new folder at the displayed path. Review the destination and try again."), this);
        updateDestinationPreview();
        setAllInputsEnabled(true);
        return;
    }

    const QString password = repo_.encrypted ? mPassword->text().trimmed() : QString();
    const int ret = seafApplet->rpcClient()->cloneRepo(info.repo_id, info.repo_version, repo_.name, worktree,
        info.token, password, info.magic, info.email, info.random_key, info.enc_version, info.more_info, &error);

    if (ret < 0) {
        if (error == "Worktree conflicts system path") {
            error = QObject::tr("The path \"%1\" conflicts with system path").arg(worktree);
        } else if (error == "Worktree conflicts existing repo") {
            error = QObject::tr("The path \"%1\" conflicts with an existing library").arg(worktree);
        } else if (error == "Library name contains invalid characters such as ':', '*', '|', '?'") {
            error = QObject::tr("Library name contains invalid characters such as ':', '*', '|', '?'");
        } else if (error == "Worktree cannot be drive root directory") {
            error = QObject::tr("The path cannot be drive root directory");
        }
        if (!manual_merge_mode_) {
            error += tr("\nThe new folder was kept at %1.")
                .arg(QDir::toNativeSeparators(worktree));
            if (!account_.hasDisableSyncWithAnyFolder()) {
                manual_merge_mode_ = true;
                setDirectoryText(worktree);
            }
            updateSyncMode();
        }
        seafApplet->warningBox(tr("Failed to add download task:\n %1").arg(error), this);
        setAllInputsEnabled(true);
    } else {
        done(QDialog::Accepted);
    }
}


void DownloadRepoDialog::onDownloadRepoRequestFailed(const ApiError& error)
{
    QString msg = tr("Failed to get repo download information:\n%1").arg(error.toString());

    seafApplet->warningBox(msg, this);

    setAllInputsEnabled(true);
}

void DownloadRepoDialog::setMergeWithExisting(const QString& localPath)
{
    original_worktree_ = SyncPaths::resolved(localPath);
    manual_merge_mode_ = true;
    setDirectoryText(localPath);
    updateSyncMode();
}

void DownloadRepoDialog::setResyncMode() {
    resync_mode_ = true;
    setAllInputsEnabled(false);
}
