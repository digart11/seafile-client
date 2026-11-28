#include <QTimer>

#include "account-info-service.h"
#include "account-mgr.h"
#include "api/api-error.h"
#include "api/requests.h"
#include "seafile-applet.h"
#include "repo-service.h"
#include "account-scope.h"

namespace
{
QString storageKey(const Account& account) {
    return AccountScope::credentials(account);
}
bool currentCredentials(const Account& requested) {
    for (const Account& account : seafApplet->accountManager()->accounts())
        if (AccountScope::matches(requested, account)) return true;
    return false;
}
}

SINGLETON_IMPL(AccountInfoService)

AccountInfoService::AccountInfoService(QObject* parent)
    : QObject(parent)
{
    clock_.start();
    refresh_timer_ = new QTimer(this);
    connect(refresh_timer_, SIGNAL(timeout()), this, SLOT(refresh()));
    // Reuse normal library refreshes, without adding storage polling.
    connect(RepoService::instance(), &RepoService::refreshSuccess, this, [this] { refresh(); });
}

void AccountInfoService::start()
{
    refresh();
}

void AccountInfoService::stop()
{
    refresh_timer_->stop();
    for (auto *request : pending_) {
        disconnect(request, nullptr, this, nullptr);
        request->cancel(); request->deleteLater();
    }
    pending_.clear();
    for (auto it = storage_states_.begin(); it != storage_states_.end(); ++it) it->pending = false;
}

void AccountInfoService::refresh()
{
    const Account account = seafApplet->accountManager()->currentAccount();
    if (!account.isValid()) {
        return;
    }
    const QString key = storageKey(account);
    if (!storage_states_[key].begin(clock_.elapsed())) return;
    FetchAccountInfoRequest* fetch_account_info_request = new FetchAccountInfoRequest(account);
    pending_.insert(key, fetch_account_info_request);
    connect(fetch_account_info_request, SIGNAL(success(const AccountInfo&)), this,
            SLOT(onFetchAccountInfoSuccess(const AccountInfo&)));
    connect(fetch_account_info_request, SIGNAL(failed(const ApiError&)), this,
            SLOT(onFetchAccountInfoFailed()));
    fetch_account_info_request->send();
}


void AccountInfoService::onFetchAccountInfoSuccess(const AccountInfo& info)
{
    FetchAccountInfoRequest *req = (FetchAccountInfoRequest *)QObject::sender();
    const QString key = storageKey(req->account());
    pending_.remove(key);
    if (currentCredentials(req->account())) {
        storage_states_[key].finish(true);
        seafApplet->accountManager()->updateAccountInfo(req->account(), info);
        emit storageChanged();
    } else storage_states_.remove(key);
    req->deleteLater();
    req = NULL;
}

void AccountInfoService::onFetchAccountInfoFailed()
{
    FetchAccountInfoRequest *req = (FetchAccountInfoRequest *)QObject::sender();
    const QString key = storageKey(req->account());
    pending_.remove(key);
    if (currentCredentials(req->account())) {
        storage_states_[key].finish(false);
        emit storageChanged();
    } else storage_states_.remove(key);
    req->deleteLater();
    req = NULL;
}

bool AccountInfoService::storageCached(const Account& account) const
{
    const auto state = storage_states_.value(storageKey(account));
    return !state.fresh || state.pending;
}
bool AccountInfoService::storageFailed(const Account& account) const
{
    return storage_states_.value(storageKey(account)).failed;
}
