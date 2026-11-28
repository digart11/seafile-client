// Production evidence/calculation code plus the real API-request lifecycle.
// Transport is mocked for lifecycle tests; the Qt timeout test uses loopback only.
#include <QtCore>
#include <QtNetwork>
#include <iostream>
#include <stdexcept>
#include <functional>
#include "../src/account-storage.h"
#include "../src/account-scope.h"
#include "../src/connection-state.h"
#include "../src/api/api-request.h"
#include "../src/api/api-client.h"
#include "../src/api/api-error.h"

namespace {
void check(bool value, const char *message) { if (!value) throw std::runtime_error(message); }
struct Event { ConnectionEvidence::Observation result; quint64 id; bool fresh; };
QList<Event> events;
SeafileApiClient *client = nullptr;
class Reply : public QNetworkReply {
public:
    Reply(QObject *parent, const QUrl& url) : QNetworkReply(parent) {
        setUrl(url); setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200); open(QIODevice::ReadOnly);
    }
    void abort() override { setError(OperationCanceledError, "cancelled"); setFinished(true); }
    qint64 readData(char *, qint64) override { return -1; }
};
class Request : public SeafileApiRequest {
public:
    int successes = 0;
    Request() : SeafileApiRequest(QUrl("https://test.invalid/seafile/api2/repos/"), METHOD_GET, "test-token") {}
    void requestSuccess(QNetworkReply&) override { ++successes; }
};
}
// Replace only the transport/application singleton in this isolated test link.
void ConnectionState::observe(const QUrl&, const QString&, Observation observation, quint64 request, bool fresh) {
    events.append({observation, request, fresh});
}
SeafileApiClient::SeafileApiClient(QObject *parent) : QObject(parent), reply_(nullptr), redirect_count_(0), use_cache_(false) { client = this; }
SeafileApiClient::~SeafileApiClient() {}
void SeafileApiClient::get(const QUrl& url) { deliberate_abort_ = false; reply_ = new Reply(this, url); }
void SeafileApiClient::post(const QUrl& url, const QByteArray&, bool) { get(url); }
void SeafileApiClient::deleteResource(const QUrl& url, const QByteArray&) { get(url); }
void SeafileApiClient::setHeader(const QString& key, const QString& value) { headers_[key] = value; }
void SeafileApiClient::doAbort() { deliberate_abort_ = true; if (reply_) reply_->abort(); }
void SeafileApiClient::httpRequestFinished() {}
void SeafileApiClient::onSslErrors(const QList<QSslError>&) {}
QUrl includeQueryParams(const QUrl& input, const QHash<QString, QString>& params) {
    QUrl url(input); QUrlQuery query(url);
    for (auto it = params.begin(); it != params.end(); ++it) query.addQueryItem(it.key(), it.value());
    url.setQuery(query); return url;
}
QByteArray buildFormData(const QHash<QString, QString>&) { return {}; }

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int passed = 0, failed = 0;
    auto test = [&](const char *name, const std::function<void()>& body) {
        try { body(); ++passed; std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& e) { ++failed; std::cerr << "FAIL " << name << ": " << e.what() << '\n'; }
    };
    using E = ConnectionEvidence;
    test("Five states, success expiry and pending evidence", [] {
        E e; check(e.state(0) == E::Unknown, "unknown initially");
        e.record(E::Started, 1, false, 0); check(e.state(0) == E::Connecting, "connecting");
        e.record(E::Succeeded, 1, false, 0); check(e.state(119999) == E::Connected, "success lifetime");
        check(e.state(120000) == E::Unknown, "expired success");
        e.record(E::Started, 2, false, 120001); check(e.state(120001) == E::Connecting, "new evidence pending");
    });
    test("Two failures and ten-second success grace", [] {
        E e; e.record(E::Started, 1, false, 0); e.record(E::Succeeded, 1, false, 0);
        e.record(E::Started, 2, false, 100); e.record(E::NetworkFailed, 2, false, 100);
        check(e.state(100) == E::Connected, "one failure retains grace");
        e.record(E::Started, 3, false, 101); e.record(E::NetworkFailed, 3, false, 101);
        check(e.state(9999) != E::Offline && e.state(10000) == E::Offline, "grace expiry");
    });
    test("Fresh refresh cannot reuse old success", [] {
        E e; e.record(E::Started, 1, false, 0); e.record(E::Succeeded, 1, false, 0);
        e.record(E::Started, 2, true, 20000); check(e.state(20000) == E::Connecting, "fresh pending");
        e.record(E::NetworkFailed, 2, false, 21000); check(e.state(21000) == E::Unknown, "one failure not falsely connected/offline");
        e.record(E::Started, 3, true, 31000); e.record(E::NetworkFailed, 3, false, 32000);
        check(e.state(32000) == E::Offline, "second actual failure");
    });
    test("Overlapping stale success, duplicate terminals and cancellation", [] {
        E e; e.record(E::Started, 1, false, 0); e.record(E::Started, 2, true, 1);
        e.record(E::Succeeded, 1, false, 2); check(e.state(2) == E::Connecting, "old success ignored");
        e.record(E::NetworkFailed, 2, false, 3); e.record(E::NetworkFailed, 2, false, 4);
        check(e.failures == 1 && e.pending.isEmpty(), "terminal counted once");
        e.record(E::Started, 3, false, 5); e.record(E::Cancelled, 3, false, 6);
        check(e.failures == 1 && e.pending.isEmpty(), "cancellation is not failure");
    });
    test("401 remains latched; 403 is not authentication failure", [] {
        E e; e.record(E::Started, 1, false, 0); e.record(E::Started, 2, false, 1);
        e.record(E::AuthenticationFailed, 1, false, 2); e.record(E::Succeeded, 2, false, 3);
        check(e.state(3) == E::AuthenticationRequired, "401 latch");
        E denied; denied.record(E::Started, 3, false, 0); denied.record(E::OtherFailed, 3, false, 1);
        check(denied.state(1) == E::Unknown && denied.failures == 0, "403 reachability only");
    });
    test("Older pending requests cannot leave a failed fresh refresh stuck Connecting", [] {
        E e; e.record(E::Started, 1, false, 0); e.record(E::Started, 2, true, 1);
        e.record(E::NetworkFailed, 2, false, 2);
        check(e.state(2) == E::Unknown, "stale pending request is not fresh evidence");
        e.record(E::Succeeded, 1, false, 3);
        check(e.state(3) == E::Unknown && e.pending.isEmpty(), "late stale terminal drains cleanly");
    });
    test("Account identity includes host, scheme, port, path, username and token generation", [] {
        Account a(QUrl("https://host.invalid/seafile"), "one", "secret");
        Account b = a; b.serverUrl.setPort(444);
        check(AccountScope::identity(a) != AccountScope::identity(b), "port isolation");
        b = a; b.serverUrl.setPath("/other"); check(AccountScope::identity(a) != AccountScope::identity(b), "path isolation");
        b = a; b.username = "two"; check(AccountScope::identity(a) != AccountScope::identity(b), "user isolation");
        b = a; b.token = "rotated"; check(AccountScope::credentials(a) != AccountScope::credentials(b) && !AccountScope::matches(a, b), "stale credential rejection");
        check(!E::belongsTo(QUrl("https://host.invalid/seafile-evil/api"), a.serverUrl) &&
              !E::belongsTo(QUrl("http://host.invalid/seafile/api"), a.serverUrl) &&
               E::belongsTo(QUrl("https://host.invalid/seafile/api"), a.serverUrl), "request origin and path isolation");
        QHash<QString, E> evidence; evidence[AccountScope::identity(a)].phase = E::Connected;
        check(evidence.value(AccountScope::identity(b)).phase == E::Connected, "same identity token guarded separately");
        b.username = "two"; check(evidence.value(AccountScope::identity(b)).phase == E::Unknown, "other account isolated");
    });
    test("API-request wiring once, fresh flag and reusable completed request", [] {
        events.clear(); Request request; request.requireFreshConnectionEvidence(); request.send(); request.send();
        check(events.size() == 1 && events.front().fresh, "one start while pending");
        client->requestSuccess(*const_cast<QNetworkReply*>(client->reply()));
        check(request.successes == 1 && events.size() == 2 && events.back().result == E::Succeeded, "one terminal");
        request.send(); client->requestSuccess(*const_cast<QNetworkReply*>(client->reply()));
        check(request.successes == 2 && events.size() == 4, "no duplicate signal connections");
    });
    test("Superseded request cancels and disconnects late callbacks", [] {
        events.clear(); Request request; int failures = 0;
        QObject::connect(&request, &SeafileApiRequest::failed, [&] { ++failures; });
        request.send(); auto *transport = client; request.cancel();
        transport->requestSuccess(*const_cast<QNetworkReply*>(transport->reply()));
        transport->networkError(QNetworkReply::OperationCanceledError, "cancelled");
        check(request.successes == 0 && failures == 0 && events.size() == 2 && events.back().result == E::Cancelled,
              "no stale delivery or duplicate evidence");
    });
    test("Destroyed pending request retires its evidence", [] {
        events.clear(); { Request request; request.send(); }
        check(events.size() == 2 && events.back().result == E::Cancelled, "destructor cancellation");
    });
    test("Timeout cancellation is a failure; explicit abort is not", [] {
        events.clear(); Request request; request.send();
        client->networkError(QNetworkReply::OperationCanceledError, "timeout");
        check(events.back().result == E::NetworkFailed, "implicit abort counts as failure");
        Request cancelled; cancelled.send(); client->cancel();
        client->networkError(QNetworkReply::OperationCanceledError, "cancelled");
        check(events.back().result == E::Cancelled, "explicit abort is neutral");
    });
    test("Actual installed Qt inactivity timeout on loopback", [] {
        QTcpServer server; check(server.listen(QHostAddress::LocalHost), "loopback listener");
        QNetworkAccessManager network; network.setTransferTimeout(60);
        auto *reply = network.get(QNetworkRequest(QUrl(QString("http://127.0.0.1:%1/no-response").arg(server.serverPort()))));
        QEventLoop loop; QTimer deadline; deadline.setSingleShot(true);
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
        deadline.start(3000); loop.exec();
        check(reply->isFinished() && reply->error() == QNetworkReply::OperationCanceledError, "Qt timeout abort semantics");
        check(E::networkResult(reply->error(), false) == E::NetworkFailed, "real timeout maps to failure");
        delete reply;
    });
    test("HTTP 200 headers do not mask an incomplete timed-out body", [] {
        QTcpServer server; check(server.listen(QHostAddress::LocalHost), "loopback listener");
        QObject::connect(&server, &QTcpServer::newConnection, [&] {
            auto *socket = server.nextPendingConnection();
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n"); socket->flush();
        });
        QNetworkAccessManager network; network.setTransferTimeout(60);
        auto *reply = network.get(QNetworkRequest(QUrl(QString("http://127.0.0.1:%1/incomplete").arg(server.serverPort()))));
        QEventLoop loop; QTimer deadline; deadline.setSingleShot(true);
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
        deadline.start(3000); loop.exec();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        check(reply->isFinished() && code == 200 && E::transportFailure(code, reply->error()), "partial HTTP 200 is not success");
        check(!E::transportFailure(403, QNetworkReply::ContentAccessDenied), "HTTP denial remains HTTP evidence");
        delete reply;
    });
    test("Finite account quota, percentage and remaining", [] {
        AccountStorage::Usage u{25, 100};
        check(u.percentage() == 25 && u.remaining() == 75 && u.barValue() == 250, "finite calculation");
        u = {150, 100}; check(u.percentage() == 150 && u.barValue() == 1000 && u.remaining() == 0, "over quota clamped bar only");
    });
    test("Unlimited quota has no invented capacity, percentage or remaining", [] {
        AccountStorage::Usage u{500, -2};
        check(u.unlimited() && !u.hasPercentage() && u.remaining() == -1 && u.barValue() == 0, "unlimited is not physical capacity");
    });
    test("Zero quota and unavailable values", [] {
        AccountStorage::Usage zero{10, 0}, unknown{-1, -1}, partial{20, -1};
        check(!zero.hasPercentage() && zero.remaining() == 0, "zero denominator");
        check(!unknown.hasPercentage() && unknown.remaining() == -1 && !partial.hasPercentage(), "unknown values");
        Account account; check(account.accountInfo.totalStorage == -1 && account.accountInfo.usedStorage == -1, "initialized unknowns");
    });
    test("Strict API byte counts and 64-bit values", [] {
        using AccountStorage::byteCount;
        check(byteCount(QVariant(), true) == -1 && byteCount("invalid", true) == -1 && byteCount(true) == -1 && byteCount(3.5) == -1, "invalid is not zero");
        check(byteCount(-2, true) == -2 && byteCount(-2) == -1 && byteCount(-3, true) == -1, "sentinels");
        check(byteCount(QString("9223372036854775808")) == -1, "overflow rejected");
        Account a; a.accountInfo.usedStorage = qint64(8)*1024*1024*1024;
        check(a.getUsedStorage() == a.accountInfo.usedStorage && byteCount(QVariant(a.accountInfo.usedStorage)) == a.accountInfo.usedStorage, "64-bit bytes retained");
    });
    test("Storage refresh deduplication, failure cache and account isolation", [] {
        AccountStorage::RefreshState a, b;
        check(a.begin(0) && !a.begin(1000) && b.begin(1000), "independent pending accounts");
        a.finish(true); check(a.fresh && !a.failed && !a.begin(29999), "successful refresh and cooldown");
        check(a.begin(30000), "refresh after cooldown"); a.finish(false);
        check(!a.fresh && a.failed && b.pending, "failure marks cached without affecting other account");
        AccountStorage::Usage lastKnown{70, 100};
        check(lastKnown.used == 70 && lastKnown.remaining() == 30, "failure does not fabricate new values");
    });
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
