#include <QtGlobal>

#include <QtWidgets>
#include <QDir>
#include <QTimer>

#include "utils/utils.h"
#include "account-mgr.h"
#include "seafile-applet.h"
#include "configurator.h"
#include "api/requests.h"
#include "rpc/rpc-client.h"
#include "rpc/clone-task.h"
#include "rpc/local-repo.h"
#include "graphite-issue-info.h"
#include "tray-icon.h"
#include "sync-error-service.h"

#include "repo-detail-dialog.h"

namespace {


const int kRefrshRepoStatusInterval = 1000; // 1s

} // namespace


RepoDetailDialog::RepoDetailDialog(const ServerRepo &repo, QWidget *parent)
    : QDialog(parent),
      repo_(repo)
{
    setupUi(this);
    const QString name = GraphiteIssues::safeLabel(repo.name);
    setWindowTitle(name.isEmpty() ? tr("Library details") : tr("Library \"%1\"").arg(name));
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    setWindowIcon(QIcon(":/images/seafile.png"));

    for (auto* label : {mRepoName, mOwnerLabel, mLpathLabel, mStatus})
        label->setTextFormat(Qt::PlainText);
    mStatus->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
    mTimeLabel->setText(translateCommitTime(repo.mtime));
    mOwnerLabel->setText(GraphiteIssues::safeLabel(QString("%1 (%2)").arg(repo.owner_name, repo.owner)));
    mSizeLabel->setText(repo.size >= 0 ? readableFileSize(repo.size) : tr("Unavailable"));

    mRepoIcon->setPixmap(repo_.getPixmap());
    mRepoName->setText(name.isEmpty() ? tr("Unknown library") : name);
    #if defined(Q_OS_MACOS)
    layout()->setContentsMargins(8, 9, 9, 4);
    layout()->setSpacing(5);
    #endif

    updateRepoStatus();
    resize(sizeHint());

    refresh_timer_ = new QTimer(this);
    connect(refresh_timer_, SIGNAL(timeout()), this, SLOT(updateRepoStatus()));
    refresh_timer_->start(kRefrshRepoStatusInterval);
}

void RepoDetailDialog::updateRepoStatus()
{
    LocalRepo r;
    QString text;
    QString help;
    bool error = false;
    auto describeIssue = [&](int code) {
        error = true;
        text = GraphiteIssues::category(code) + "\n" + GraphiteIssues::reason(code);
        help = GraphiteIssues::guidance(code);
        if (code >= 0 && code != SYNC_ERROR_ID_NO_ERROR)
            help += "\n" + tr("Error code: %1").arg(code);
    };
    seafApplet->rpcClient()->getLocalRepo(repo_.id, &r);
    lpathLabel->setVisible(r.isValid());
    mLpathLabel->setVisible(r.isValid());
    if (r.isValid()) {
        mLpathLabel->setText(QDir::toNativeSeparators(GraphiteIssues::safeLabel(r.worktree)));
        if (r.sync_state == LocalRepo::SYNC_STATE_ERROR) {
            describeIssue(r.sync_error_code);
        } else if (r.sync_state==LocalRepo::SYNC_STATE_DONE && (seafApplet->trayIcon()->hasReport(r.id) ||
                   LastSyncError::instance()->getRepoSyncError(r.id)>=0)) {
            text=tr("Check sync issues");
        } else {
            text = r.sync_state_str;
            if (r.sync_state == LocalRepo::SYNC_STATE_ING && r.has_data_transfer && r.rt_state == "data") {
                if (r.transfer_percentage >= 0)
                    text += tr(", %1% of blocks").arg(r.transfer_percentage);
                if (r.transfer_rate >= 0)
                    text += tr(", %1 KiB/s").arg(r.transfer_rate / 1024.0, 0, 'f', 1);
            }
        }

        int sync_interval = 0;
        QString interval_string;
        if (seafApplet->rpcClient()->getRepoProperty(r.id, "sync-interval", &interval_string) == 0) {
            sync_interval = interval_string.toInt();
            if (sync_interval > 0) {
                mSyncInterval->setText(tr("every %1 seconds").arg(sync_interval));
            } else {
                mSyncIntervalLabel->hide();
                mSyncInterval->hide();
            }
        }

    } else {
        std::vector<CloneTask> tasks;
        seafApplet->rpcClient()->getCloneTasks(&tasks);

        CloneTask task;

        if (!tasks.empty()) {
            for (size_t i = 0; i < tasks.size(); ++i) {
                CloneTask clone_task = tasks[i];
                if (clone_task.repo_id == repo_.id) {
                    task = clone_task;
                    break;
                }
            }
        }

        if (task.isValid() && task.isDisplayable()) {
            if (task.state == "error" || !task.error_str.isEmpty()) {
                describeIssue(task.error_code);
            } else {
                text = task.state_str;
            }
        } else {
            text = tr("This library is not downloaded yet");
        }

        mSyncIntervalLabel->hide();
        mSyncInterval->hide();
    }

    if (mStatus->property("syncError").toBool() != error) {
        mStatus->setProperty("syncError", error);
        mStatus->style()->unpolish(mStatus);
        mStatus->style()->polish(mStatus);
    }
    mStatus->setToolTip(help);
    mStatus->setAccessibleDescription(help);
    mStatus->setText(text);
}
