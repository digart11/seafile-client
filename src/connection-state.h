#ifndef SEAFILE_CONNECTION_STATE_H
#define SEAFILE_CONNECTION_STATE_H

#include <QObject>
#include <QHash>
#include <QByteArray>
#include <QElapsedTimer>
#include "account.h"
#include "connection-evidence.h"

// Presentation evidence from existing authenticated API requests. No probes,
// retries, authentication changes or network-manager resets originate here.
class ConnectionState : public QObject {
    Q_OBJECT
public:
    using State = ConnectionEvidence::State;
    using Observation = ConnectionEvidence::Observation;
    static constexpr State Unknown = ConnectionEvidence::Unknown, Connecting = ConnectionEvidence::Connecting,
        Connected = ConnectionEvidence::Connected, Offline = ConnectionEvidence::Offline,
        AuthenticationRequired = ConnectionEvidence::AuthenticationRequired;
    static constexpr Observation Started = ConnectionEvidence::Started, Succeeded = ConnectionEvidence::Succeeded,
        NetworkFailed = ConnectionEvidence::NetworkFailed, AuthenticationFailed = ConnectionEvidence::AuthenticationFailed,
        OtherFailed = ConnectionEvidence::OtherFailed, Cancelled = ConnectionEvidence::Cancelled;
    static ConnectionState *instance();
    static void observe(const QUrl& url, const QString& token, Observation observation,
                        quint64 request, bool fresh = false);
    State state(const Account& account) const;
signals:
    void changed();
private:
    ConnectionState();
    void record(const QUrl& url, const QString& token, Observation observation, quint64 request, bool fresh);
    struct Evidence {
        QByteArray generation;
        ConnectionEvidence value;
    };
    QHash<QString, Evidence> evidence_;
    QElapsedTimer clock_;
};

#endif
