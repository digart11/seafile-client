#ifndef SEAFILE_CLIENT_ACCOUNT_INFO_SERVICE_H
#define SEAFILE_CLIENT_ACCOUNT_INFO_SERVICE_H

#include <QObject>
#include <QList>
#include <QUrl>
#include <QHash>
#include <QElapsedTimer>
#include "account-storage.h"

#include "utils/singleton.h"

class QTimer;

class FetchAccountInfoRequest;
class ApiError;
class AccountInfo;
class Account;


class AccountInfoService : public QObject
{
    Q_OBJECT
    SINGLETON_DEFINE(AccountInfoService)

public:
    void start();
    void stop();
    bool storageCached(const Account& account) const;
    bool storageFailed(const Account& account) const;
signals:
    void storageChanged();

public slots:               
    void refresh();

private slots:
    void onFetchAccountInfoSuccess(const AccountInfo& info);
    void onFetchAccountInfoFailed();

private:
    Q_DISABLE_COPY(AccountInfoService)
    AccountInfoService(QObject *parent=0);

    QTimer *refresh_timer_;
    QHash<QString, FetchAccountInfoRequest*> pending_;
    QHash<QString, AccountStorage::RefreshState> storage_states_;
    QElapsedTimer clock_;
};


#endif // SEAFILE_CLIENT_ACCOUNT_INFO_SERVICE_H
