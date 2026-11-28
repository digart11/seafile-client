#ifndef SEAFILE_CONNECTION_EVIDENCE_H
#define SEAFILE_CONNECTION_EVIDENCE_H
#include <QSet>
#include <QUrl>
#include <QNetworkReply>

// Deterministic presentation evidence; never starts a request or a timer.
struct ConnectionEvidence {
    enum State { Unknown, Connecting, Connected, Offline, AuthenticationRequired };
    enum Observation { Started, Succeeded, NetworkFailed, AuthenticationFailed, OtherFailed, Cancelled };
    State phase = Unknown;
    QSet<quint64> pending;
    int failures = 0;
    qint64 lastSuccess = -1;
    quint64 lastOutcome = 0;
    bool relevantPending() const {
        for (quint64 request : pending) if (request >= lastOutcome) return true;
        return false;
    }
    void record(Observation observation, quint64 request, bool fresh, qint64 now) {
        if (observation == Started) {
            if (pending.contains(request)) return;
            pending.insert(request);
            if (fresh) lastOutcome = qMax(lastOutcome, request);
            if (phase != AuthenticationRequired && (fresh || phase == Unknown ||
                (phase == Connected && now-lastSuccess >= 120000))) phase = Connecting;
            return;
        }
        if (!pending.remove(request)) return; // Ignore duplicate/stale terminals.
        if (observation == AuthenticationFailed) { phase = AuthenticationRequired; return; }
        if (phase == AuthenticationRequired) return;
        if (request < lastOutcome) {
            if (phase == Connecting && !relevantPending()) phase = Unknown;
            return;
        }
        // Cancellation supplies no reachability evidence and cannot invalidate
        // the result of a different, still-running request.
        if (observation == Cancelled) {
            if (phase == Connecting && !relevantPending()) phase = Unknown;
            return;
        }
        lastOutcome = request;
        if (observation == Succeeded) {
            phase = Connected; failures = 0; lastSuccess = now;
        } else if (observation == NetworkFailed) {
            ++failures;
            if (failures >= 2 && (lastSuccess < 0 || now-lastSuccess >= 10000)) phase = Offline;
            else if (phase == Connecting && !relevantPending()) phase = Unknown;
        } else if (observation == OtherFailed) {
            failures = 0;
            if (phase == Offline || (phase == Connecting && !relevantPending())) phase = Unknown;
        }
    }
    State state(qint64 now) const {
        if (phase == AuthenticationRequired) return AuthenticationRequired;
        if (phase == Connecting && relevantPending()) return Connecting;
        if (failures >= 2 && (lastSuccess < 0 || now-lastSuccess >= 10000)) return Offline;
        if (phase == Connected && now-lastSuccess >= 120000) return relevantPending() ? Connecting : Unknown;
        if (phase == Connecting) return Unknown;
        return phase;
    }
    static Observation networkResult(QNetworkReply::NetworkError error, bool deliberateAbort) {
        // Qt 6.8's transfer timeout calls abort(), reporting OperationCanceled.
        return error == QNetworkReply::OperationCanceledError && deliberateAbort ? Cancelled : NetworkFailed;
    }
    static bool transportFailure(int httpCode, QNetworkReply::NetworkError error) {
        // A stalled response may already have HTTP 200 headers. That does not
        // turn an incomplete transport into a successful authenticated request.
        return error != QNetworkReply::NoError && (httpCode == 0 || error < QNetworkReply::ContentAccessDenied);
    }
    static bool belongsTo(const QUrl& request, const QUrl& base) {
        QString prefix = base.path();
        if (!prefix.endsWith('/')) prefix += '/';
        return request.scheme() == base.scheme() && request.host() == base.host() &&
            request.port(request.scheme() == "https" ? 443 : 80) == base.port(base.scheme() == "https" ? 443 : 80) &&
            (request.path() == base.path() || request.path().startsWith(prefix));
    }
};
#endif
