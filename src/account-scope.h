#ifndef SEAFILE_ACCOUNT_SCOPE_H
#define SEAFILE_ACCOUNT_SCOPE_H
#include <QCryptographicHash>
#include "account.h"
namespace AccountScope {
// Account::getSignature() historically omits port/path. Presentation caches
// must distinguish accounts on different Seafile installations of one host.
inline QString identity(const Account& account) {
    const QByteArray origin = account.serverUrl.toEncoded(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
    return QString::fromLatin1(QCryptographicHash::hash(origin + '\n' + account.username.toUtf8(), QCryptographicHash::Sha256).toHex());
}
inline QString credentials(const Account& account) {
    return identity(account) + "/" + QString::fromLatin1(QCryptographicHash::hash(account.token.toUtf8(), QCryptographicHash::Sha256).toHex());
}
inline bool matches(const Account& requested, const Account& current) {
    return current.isValid() && current == requested && current.token == requested.token;
}
}
#endif
