#include <QTimer>
#include <QScopedValueRollback>
#include "notification-drain.h"
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonValue>
#include <QRegularExpression>

#include "utils/utils.h"
#include "utils/translate-commit-desc.h"
#include "utils/json-utils.h"
#include "utils/file-utils.h"
#include "seafile-applet.h"
#include "daemon-mgr.h"
#include "settings-mgr.h"
#include "rpc/rpc-client.h"
#include "rpc/sync-error.h"
#include "ui/tray-icon.h"
#include "ui/graphite-issue-info.h"
#include "sync-error-service.h"
#ifdef Q_OS_WIN
#include "ext-handler.h"
#endif

#include "message-poller.h"
#if defined(_MSC_VER)
#include "include/seafile-error.h"
#else
#include <seafile/seafile-error.h>
#endif

struct SyncNotification {
    QString type;
    QString content;

    static SyncNotification fromJson(const json_t* json);
};


MessagePoller::MessagePoller(QObject *parent): QObject(parent)
{
    rpc_client_ = new SeafileRpcClient();
    check_notification_timer_ = new QTimer(this);
    connect(check_notification_timer_, SIGNAL(timeout()), this, SLOT(checkNotification()));
}

MessagePoller::~MessagePoller()
{
    delete check_notification_timer_;
    delete rpc_client_;
}

void MessagePoller::start()
{
    rpc_client_->tryConnectDaemon();
    check_notification_timer_->start(NotificationDrain::idleMs);
    connect(seafApplet->daemonManager(), SIGNAL(daemonDead()), this, SLOT(onDaemonDead()));
    connect(seafApplet->daemonManager(), SIGNAL(daemonRestarted()), this, SLOT(onDaemonRestarted()));
}

void MessagePoller::onDaemonDead()
{
    qDebug("pausing message poller when daemon is dead");
    check_notification_timer_->stop();
    ++daemon_generation_;
    reminders_.clear();
}

void MessagePoller::onDaemonRestarted()
{
    qDebug("reviving message poller when daemon is restarted");
    ++daemon_generation_;
    reminders_.clear();
    if (rpc_client_) {
        delete rpc_client_;
    }
    rpc_client_ = new SeafileRpcClient();
    rpc_client_->tryConnectDaemon();
    check_notification_timer_->start(NotificationDrain::idleMs);
}

void MessagePoller::checkNotification()
{
    // A modal bulk-deletion prompt can run a nested event loop.
    if (draining_ || !check_notification_timer_->isActive())
        return;
    QScopedValueRollback<bool> guard(draining_, true);
    const auto generation = daemon_generation_;
    const int interval = NotificationDrain::nextInterval([this, generation] {
        if (daemon_generation_ != generation || !check_notification_timer_->isActive())
            return false;
        if (!reminders_.isEmpty()) {
            processNotification({QStringLiteral("sync.del_confirmation"), reminders_.dequeue()});
            return true;
        }
        json_t *ret = nullptr;
        if (!rpc_client_->getSyncNotification(&ret))
            return false;
        const SyncNotification notification = SyncNotification::fromJson(ret);
        json_decref(ret);
        processNotification(notification);
        return true;
    });
    if (daemon_generation_ == generation && check_notification_timer_->isActive()
        && check_notification_timer_->interval() != interval)
        check_notification_timer_->setInterval(interval);
}

SyncNotification SyncNotification::fromJson(const json_t *root)
{
    SyncNotification notification;
    Json json(root);

    // char *s = json_dumps(root, 0);
    // printf ("[%s] %s\n", QDateTime::currentDateTime().toString().toUtf8().data(), s);
    // qWarning ("[%s] %s\n", QDateTime::currentDateTime().toString().toUtf8().data(), s);
    // free (s);

    notification.type = json.getString("type");
    notification.content = json.getString("content");
    return notification;
}

void MessagePoller::processNotification(const SyncNotification& notification)
{
    const QString& type = notification.type;
    const QString& content = notification.content;
    if (type == "transfer") {
        // empty
    } else if (type == "sync.multipart_upload") {
        // A partial-upload notification is not final synchronization completion.
        // Do not promote it to a successful-sync desktop notification/history.
        return;
    } else if (type == "sync.done") {
        /* format: a concatenation of (repo_name, repo_id, commmit_id,
         * previous_commit_id, description), separated by tabs */
        QStringList slist = content.split("\t");
        if (slist.count() != 5) {
            qWarning("Bad sync.done message format");
            return;
        }

        // A completed task and outstanding file reports can coexist.
        const auto name=GraphiteIssues::safeLabel(slist.at(0));
        const QString title=name.isEmpty()?tr("Sync activity"):tr("Sync activity · %1").arg(name);
        QString repo_id = slist.at(1).trimmed();
        QString commit_id = slist.at(2).trimmed();
        QString previous_commit_id = slist.at(3).trimmed();
        QString desc = slist.at(4).trimmed();
        emit syncCompleted(repo_id, commit_id);

#ifdef Q_OS_WIN
        SeafileExtensionHandler::instance()->notifySelectiveRepoChanged(repo_id);
#endif
        const auto detail=GraphiteIssues::safeLabel(translateCommitDesc(desc));
        seafApplet->trayIcon()->showMessage(title,detail.isEmpty()?tr("Open the activity history for details."):detail, repo_id, commit_id, previous_commit_id,
            QSystemTrayIcon::Information, false, SettingsManager::NotificationCompletion);

    } else if (type == "sync.error") {
        // Parsing errors can include part of a URL or credential in their
        // diagnostic text. Never log or forward the original payload.
        const QJsonDocument object = QJsonDocument::fromJson(content.toUtf8());
        const int err_id = object["err_id"].toInt(-1);
        if (!object.isObject() || err_id < 0 || err_id >= N_SYNC_ERROR_ID) {
            qWarning("Malformed sync error notification");
            return;
        }
        if (err_id == SYNC_ERROR_ID_NO_ERROR) return;

        const QString repo_id = object["repo_id"].toString();
        const QString library = GraphiteIssues::safeLabel(object["repo_name"].toString());
        const QString path = GraphiteIssues::pathText(object["path"].toString(),repo_id);

#ifdef Q_OS_WIN
        SeafileExtensionHandler::instance()->notifySelectiveRepoChanged(repo_id);
#endif
        switch (err_id) {
        case SYNC_ERROR_ID_FILE_LOCKED_BY_APP:
        case SYNC_ERROR_ID_INDEX_ERROR:
        case SYNC_ERROR_ID_PATH_END_SPACE_PERIOD:
        case SYNC_ERROR_ID_PATH_INVALID_CHARACTER:
        case SYNC_ERROR_ID_UPDATE_TO_READ_ONLY_REPO:
        case SYNC_ERROR_ID_REMOVE_UNCOMMITTED_FOLDER:
        case SYNC_ERROR_ID_CHECKOUT_FILE:
#if !defined(Q_OS_WIN32)
        case SYNC_ERROR_ID_INVALID_PATH_ON_WINDOWS:
#endif
        case SYNC_ERROR_ID_CASE_CONFLICT:
        case SYNC_ERROR_ID_WATCH_FAILED:
            LastSyncError::instance()->flagRepoSyncError(repo_id, err_id);
            break;
        }

        const bool pending = err_id == SYNC_ERROR_ID_DEL_CONFIRMATION_PENDING;
        const bool conflict = GraphiteIssues::isConflict(err_id);
        const QString category = pending ? tr("Deletion pending") : GraphiteIssues::category(err_id);
        const QString title = library.isEmpty() ? category : category + " · " + library;
        // Only code-derived explanations enter history. Keep the reported
        // path separate so it can be absent and never becomes part of a reason.
        QString message = pending ? tr("Waiting for confirmation to delete files")
                                  : GraphiteIssues::reason(err_id);
        if (!pending) {
            const QString next = GraphiteIssues::guidance(err_id);
            if (!next.isEmpty()) message += "\n" + next;
            const QString code = tr("Sync error %1").arg(err_id);
            seafApplet->trayIcon()->rememberReport(err_id,repo_id,library,path);
            emit syncProblem(repo_id, path, message + "\n" + code, conflict);
        }

        // Windows may truncate a long toast. Preserve the basename and leave
        // room for the explanation. History retains the complete safe path.
        QString display = path;
        if (display.size() > 90) display = QStringLiteral("…") + display.right(89);
        if (!display.isEmpty()) display += "\n";
        seafApplet->trayIcon()->showMessage(title, display + message, repo_id,
            QString(), QString(), QSystemTrayIcon::Information, true,
            conflict ? SettingsManager::NotificationConflict : SettingsManager::NotificationSyncError);

    } else if (type == "repo.remove") {
        /* format : <repo_name> */
        QString repo_name = content;
        QString buf = tr("Folder for library %1 is removed or moved. The library is unsynced.").arg(repo_name);
        seafApplet->trayIcon()->showMessage(getBrand(), buf);

    } else if (type == "sync.del_confirmation") {
        QJsonParseError error;
        QJsonDocument doc = QJsonDocument::fromJson(content.toUtf8(), &error);
        if (doc.isNull()) {
            qWarning() << "Failed to parse json:" << error.errorString();
            return;
        } else if (!doc.isObject()) {
            qWarning() << "Malformed json string:" << content;
            return;
        }

        const auto id = doc["confirmation_id"].toString();
        const auto library = doc["repo_name"].toString();
        const auto detail = doc["delete_files"].toString();
        if (id.isEmpty() || library.isEmpty() || detail.isEmpty()) {
            seafApplet->warningBox(tr("An incomplete deletion request was blocked. Check the sync errors before continuing."));
            return;
        }
        const auto generation = daemon_generation_;
        const auto decision = seafApplet->deletingConfirmationBox(
            tr("Pending local deletions in %1\n%2").arg(library, detail),
            tr("Deleting on the server also affects other synced devices. Resync rebuilds the library link. "
               "Choose Decide later to leave the changes pending and review them again in five minutes."));
        if (daemon_generation_ != generation)
            return;
        if (decision != SeafileApplet::DeletionDecision::Later) {
            if (rpc_client_->addDelConfirmation(id, decision == SeafileApplet::DeletionDecision::Resync))
                return;
            seafApplet->warningBox(tr("Could not confirm the change with the sync service. Check the library status."));
        }
        // No daemon response means the deletion stays blocked. Reminders are
        // process-local and must never approve a decision on a new connection.
        QTimer::singleShot(5 * 60 * 1000, this, [this, generation, content] {
            if (daemon_generation_ == generation)
                reminders_.enqueue(content);
        });
    }
}
