#ifndef SEAFILE_CLIENT_MESSAGE_POLLER_H
#define SEAFILE_CLIENT_MESSAGE_POLLER_H

#include <QObject>
#include <QQueue>
#include <QString>

class QTimer;
class SeafileRpcClient;

struct SyncNotification;

class MessagePoller : public QObject {
    Q_OBJECT
public:
    MessagePoller(QObject *parent=0);
    ~MessagePoller();

    void start();

signals:
    void syncCompleted(const QString& repoId, const QString& commitId);
    void syncProblem(const QString& repoId, const QString& path, const QString& message, bool conflict);

private slots:
    void onDaemonDead();
    void onDaemonRestarted();
    void checkNotification();

private:
    Q_DISABLE_COPY(MessagePoller)

    void processNotification(const SyncNotification& notification);

    SeafileRpcClient *rpc_client_;

    QTimer *check_notification_timer_;
    bool draining_ = false;
    quint64 daemon_generation_ = 0;
    QQueue<QString> reminders_;
};

#endif // SEAFILE_CLIENT_MESSAGE_POLLER_H
