#include "connection-state.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include "seafile-applet.h"
#include "account-mgr.h"
#include "account-scope.h"

namespace {
QByteArray generation(const Account& account)
{
    return QCryptographicHash::hash(account.token.toUtf8(), QCryptographicHash::Sha256);
}

}

ConnectionState *ConnectionState::instance()
{
    static ConnectionState service;
    return &service;
}
ConnectionState::ConnectionState()
{
    clock_.start();
    auto *accounts = seafApplet->accountManager();
    connect(accounts, &AccountManager::accountsChanged, this, [this, accounts] {
        QHash<QString, QByteArray> active;
        for (const Account& account : accounts->accounts()) active.insert(AccountScope::identity(account), generation(account));
        for (auto it = evidence_.begin(); it != evidence_.end();) {
            if (!active.contains(it.key()) || active.value(it.key()) != it->generation) it = evidence_.erase(it);
            else ++it;
        }
        emit changed();
    });
    connect(accounts, &AccountManager::accountRequireRelogin, this, [this](const Account& account) {
        Evidence& entry = evidence_[AccountScope::identity(account)];
        entry.generation = generation(account);
        entry.value.phase = AuthenticationRequired;
        emit changed();
    });
}
void ConnectionState::observe(const QUrl& url, const QString& token, Observation observation, quint64 request, bool fresh)
{
    if (token.isEmpty() || !QCoreApplication::instance() || QCoreApplication::closingDown()) return;
    // API requests may originate in different threads. Evidence/UI stays on
    // the application thread, and only current account/token pairs are accepted.
    QMetaObject::invokeMethod(QCoreApplication::instance(), [url, token, observation, request, fresh] {
        if (seafApplet && !QCoreApplication::closingDown() && !seafApplet->closingDown())
            instance()->record(url, token, observation, request, fresh);
    }, Qt::AutoConnection);
}
void ConnectionState::record(const QUrl& url, const QString& token, Observation observation, quint64 request, bool fresh)
{
    for (const Account& account : seafApplet->accountManager()->accounts()) {
        if (!account.isValid() || token != account.token || !ConnectionEvidence::belongsTo(url, account.serverUrl)) continue;
        Evidence& entry = evidence_[AccountScope::identity(account)];
        const QByteArray current = generation(account);
        if (entry.generation != current) { entry = Evidence(); entry.generation = current; }
        entry.value.record(observation, request, fresh, clock_.elapsed());
        emit changed();
    }
}
ConnectionState::State ConnectionState::state(const Account& account) const
{
    if (!account.isValid()) return account.username.isEmpty() ? Unknown : AuthenticationRequired;
    const auto it = evidence_.constFind(AccountScope::identity(account));
    if (it == evidence_.cend() || it->generation != generation(account)) return Unknown;
    return it->value.state(clock_.elapsed());
}
