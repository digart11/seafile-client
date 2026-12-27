#include <QDir>
#include <QSaveFile>
#include <QImage>
#include <QQueue>
#include <QHash>
#include <QTimer>
#include <QDateTime>

#include "seafile-applet.h"
#include "configurator.h"
#include "account-mgr.h"
#include "account-scope.h"
#include "api/requests.h"
#include "utils/paint-utils.h"
#include "utils/utils.h"

#include <sqlite3.h>
#include "avatar-service.h"

namespace {

const int kCheckPendingInterval = 1000; // 1s
const char *kAvatarsDirName = "avatars";
const qint64 kExpireTimeIntevalMsec = 300 * 1000; // 5min

bool loadTimeStampCB(sqlite3_stmt *stmt, void* data)
{
    qint64* mtime = reinterpret_cast<qint64*>(data);

    *mtime = sqlite3_column_int64(stmt, 0);

    return true;
}

} // namespace

const int AvatarService::kAvatarSize = 40;
const int kAvatarSizeFromServer = 256;

struct PendingRequestInfo {
    int last_wait;
    int time_to_wait;

    void backoff() {
        last_wait = qMax(last_wait, 1) * 2;
        time_to_wait = last_wait;
    }

    bool isReady() {
        return time_to_wait == 0;
    }

    void tick() {
        time_to_wait = qMax(0, time_to_wait - 1);
    }
};

class PendingAvatarRequestQueue
{
public:
    PendingAvatarRequestQueue() {};

    void enqueue(const QString& email) {
        if (q_.contains(email)) {
            return;
        }
        // if we have set an expire time, and we haven't reached it yet
        if (expire_time_.contains(email) &&
            QDateTime::currentMSecsSinceEpoch() <= expire_time_[email]) {
            return;
        }
        // update expire time
        expire_time_[email] = QDateTime::currentMSecsSinceEpoch() + kExpireTimeIntevalMsec;

        q_.enqueue(email);
    }

    void enqueueAndBackoff(const QString& email) {
        PendingRequestInfo& info = wait_[email];
        info.backoff();

        enqueue(email);
    }

    void clearWait(const QString& email) {
        wait_.remove(email);
    }

    void tick() {
        QListIterator<QString> iter(q_);

        while (iter.hasNext()) {
            QString email = iter.next();
            if (wait_.contains(email)) {
                PendingRequestInfo& info = wait_[email];
                info.tick();
            }
        }
    }

    QString dequeue() {
        int i = 0, n = q_.size();
        while (i++ < n) {
            if (q_.isEmpty()) {
                return QString();
            }

            QString email = q_.dequeue();

            PendingRequestInfo info = wait_.value(email);
            if (info.isReady()) {
                return email;
            } else {
                q_.enqueue(email);
            }
        }

        return QString();
    }

    void reset() {
        q_.clear();
        wait_.clear();
        expire_time_.clear();
    }

private:
    QQueue<QString> q_;

    QHash<QString, PendingRequestInfo> wait_;
    QHash<QString, qint64> expire_time_;
};

AvatarService* AvatarService::singleton_;

AvatarService* AvatarService::instance()
{
    if (singleton_ == NULL) {
        static AvatarService instance;
        singleton_ = &instance;
    }

    return singleton_;
}


AvatarService::AvatarService(QObject *parent)
    : QObject(parent), get_avatar_req_(NULL)
{
    queue_ = new PendingAvatarRequestQueue;

    timer_ = new QTimer(this);

    connect(timer_, SIGNAL(timeout()), this, SLOT(checkPendingRequests()));

    connect(seafApplet->accountManager(), SIGNAL(accountsChanged()),
            this, SLOT(onAccountChanged()));
}

void AvatarService::start()
{
    QDir seafile_dir(seafApplet->configurator()->seafileDir());

    if (!seafile_dir.mkpath(kAvatarsDirName)) {
        qWarning("Failed to create avatars folder");
        QString err_msg = tr("Failed to create avatars folder");
        seafApplet->errorAndExit(err_msg);
    }

    avatars_dir_ = seafile_dir.filePath(kAvatarsDirName);

    do {
        const char *errmsg;
        QString db_path = QDir(seafApplet->configurator()->seafileDir()).filePath("accounts.db");
        if (sqlite3_open (db_path.toUtf8().data(), &autoupdate_db_)) {
            errmsg = sqlite3_errmsg (autoupdate_db_);
            qWarning("failed to avatar autoupdate database %s: %s",
                    db_path.toUtf8().data(), errmsg ? errmsg : "no error given");

            sqlite3_close(autoupdate_db_);
            autoupdate_db_ = NULL;
            break;
        }

        // enabling foreign keys, it must be done manually from each connection
        // and this feature is only supported from sqlite 3.6.19
        const char *sql = "PRAGMA foreign_keys=ON;";
        if (sqlite_query_exec (autoupdate_db_, sql) < 0) {
            qWarning("sqlite version is too low to support foreign key feature\n");
            qWarning("feature avatar autoupdate is disabled\n");
            sqlite3_close(autoupdate_db_);
            autoupdate_db_ = NULL;
            break;
        }

        // create Avatar table
        sql = "CREATE TABLE IF NOT EXISTS Avatar ("
            "filename TEXT PRIMARY KEY, timestamp BIGINT, "
            "url VARCHAR(24), username VARCHAR(15), "
            "FOREIGN KEY(url, username) REFERENCES Accounts(url, username) "
            "ON DELETE CASCADE ON UPDATE CASCADE )";
        if (sqlite_query_exec (autoupdate_db_, sql) < 0) {
            qWarning("failed to create avatar table\n");
            sqlite3_close(autoupdate_db_);
            autoupdate_db_ = NULL;
        }
    } while (0);

    onAccountChanged();
    timer_->start(kCheckPendingInterval);
}

QString AvatarService::avatarPathForEmail(const Account& account, const QString& email) const
{
    // The same username can exist at different ports or paths on one host.
    const QString key = AccountScope::identity(account) + "/" + email + "/" +
                        QString::number(kAvatarSizeFromServer);
    return QDir(avatars_dir_).filePath(::md5(key));
}

qint64 AvatarService::cachedTimestamp(const Account& account, const QString& path) const
{
    if (!autoupdate_db_) return -1;
    qint64 mtime = -1;
    char *sql = sqlite3_mprintf(
        "SELECT timestamp FROM Avatar WHERE filename = %Q AND url = %Q AND username = %Q",
        path.toUtf8().data(), account.serverUrl.toEncoded().data(), account.username.toUtf8().data());
    sqlite_foreach_selected_row(autoupdate_db_, sql, loadTimeStampCB, &mtime);
    sqlite3_free(sql);
    return mtime;
}

QImage AvatarService::loadAvatarFromLocal(const Account& account, const QString& email)
{
    const QString path = avatarPathForEmail(account, email);
    const auto hit = cache_.constFind(path);
    if (hit != cache_.constEnd()) return hit.value();

    QImage image(path);
    qint64 mtime = -1;
    if (!image.isNull()) {
        mtime = cachedTimestamp(account, path);
    } else {
        // Only reuse a 9.0.22 host-only file when its database row identifies
        // this exact account. Leave the old file and row in place for rollback.
        const auto legacy = QDir(avatars_dir_).filePath(::md5(account.serverUrl.host() +
                            email + "/" + QString::number(kAvatarSizeFromServer)));
        if (QFileInfo::exists(legacy)) {
            mtime = cachedTimestamp(account, legacy);
            if (mtime >= 0) image.load(legacy);
        }
    }
    // A missing or undecodable image needs an unconditional fetch. A cache
    // miss is never a reason to write to the account database.
    if (!image.isNull()) {
        cache_.insert(path, image);
        timestamps_.insert(path, mtime);
    }
    return image;
}

void AvatarService::fetchImageFromServer(const QString& email)
{
    if (get_avatar_req_) {
        if (email == get_avatar_req_->email()) {
            return;
        }
        queue_->enqueue(email);
        return;
    }

    const Account account = seafApplet->accountManager()->currentAccount();
    if (!account.isValid()) return;
    const qint64 mtime = timestamps_.value(avatarPathForEmail(account, email), -1);
    get_avatar_req_ = new GetAvatarRequest(account, email, mtime, kAvatarSizeFromServer);

    connect(get_avatar_req_, SIGNAL(success(const QImage&)),
            this, SLOT(onGetAvatarSuccess(const QImage&)));
    connect(get_avatar_req_, SIGNAL(failed(const ApiError&)),
            this, SLOT(onGetAvatarFailed(const ApiError&)));

    get_avatar_req_->send();
}

void AvatarService::onGetAvatarSuccess(const QImage& img)
{
    if (!get_avatar_req_ || sender() != get_avatar_req_) return;
    auto *request = get_avatar_req_;
    get_avatar_req_ = nullptr;
    request->deleteLater();
    const Account account = request->account();
    if (!AccountScope::matches(account, seafApplet->accountManager()->currentAccount())) return;

    const QString email = request->email();
    queue_->clearWait(email);
    if (img.isNull()) return; // Server reported no change.

    const QString path = avatarPathForEmail(account, email);
    if (timestamps_.contains(path) && timestamps_.value(path) == request->mtime()
        && cache_.value(path) == img) return;
    cache_.insert(path, img);
    timestamps_.insert(path, request->mtime());

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || !img.save(&file, "PNG") || !file.commit()) {
        qWarning("Unable to save updated avatar");
    } else if (autoupdate_db_) {
        char *sql = sqlite3_mprintf(
            "REPLACE INTO Avatar(filename, timestamp, url, username) "
            "VALUES (%Q, %Q, %Q, %Q)",
            path.toUtf8().data(), QString::number(request->mtime()).toUtf8().data(),
            account.serverUrl.toEncoded().data(), account.username.toUtf8().data());
        sqlite_query_exec(autoupdate_db_, sql);
        sqlite3_free(sql);
    }
    emit avatarUpdated(email, img);
}

void AvatarService::onGetAvatarFailed(const ApiError&)
{
    if (!get_avatar_req_ || sender() != get_avatar_req_) return;
    auto *request = get_avatar_req_;
    get_avatar_req_ = nullptr;
    request->deleteLater();
    if (AccountScope::matches(request->account(), seafApplet->accountManager()->currentAccount()))
        queue_->enqueueAndBackoff(request->email());
}

QImage AvatarService::getAvatar(const QString& email)
{
    const Account account = seafApplet->accountManager()->currentAccount();
    if (!account.isValid() || email.isEmpty() || avatars_dir_.isEmpty())
        return QImage(":/images/account.png");
    const QImage img = loadAvatarFromLocal(account, email);
    if ((autoupdate_db_ || img.isNull()) && (!get_avatar_req_ || get_avatar_req_->email() != email))
        queue_->enqueue(email);
    return img.isNull() ? QImage(":/images/account.png") : img;
}

void AvatarService::checkPendingRequests()
{
    queue_->tick();

    if (get_avatar_req_ != NULL) {
        return;
    }

    QString email = queue_->dequeue();
    if (!email.isEmpty()) {
        fetchImageFromServer(email);
    }
}

void AvatarService::onAccountChanged()
{
    const Account account = seafApplet->accountManager()->currentAccount();
    const QString scope = account.isValid() ? AccountScope::credentials(account) : QString();
    if (scope == session_scope_) return;
    session_scope_ = scope;
    queue_->reset();
    if (get_avatar_req_) {
        disconnect(get_avatar_req_, nullptr, this, nullptr);
        get_avatar_req_->cancel();
        get_avatar_req_->deleteLater();
        get_avatar_req_ = NULL;
    }
    cache_.clear();
    timestamps_.clear();
}
