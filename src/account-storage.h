#ifndef SEAFILE_ACCOUNT_STORAGE_H
#define SEAFILE_ACCOUNT_STORAGE_H
#include <QVariant>
#include <QRegularExpression>
#include <QtMath>
namespace AccountStorage {
// -2 is Seafile's unlimited quota sentinel; -1 is unavailable. Neither is
// physical server capacity. Accept only integer byte counts.
inline qint64 byteCount(const QVariant& value, bool quota = false) {
    const int type = value.userType();
    if (type != QMetaType::Int && type != QMetaType::UInt && type != QMetaType::LongLong &&
        type != QMetaType::ULongLong && type != QMetaType::QString) return -1;
    if (type == QMetaType::QString && !QRegularExpression("^-?[0-9]+$").match(value.toString()).hasMatch()) return -1;
    bool ok = false;
    const qint64 bytes = value.toString().toLongLong(&ok);
    return ok && (bytes >= 0 || (quota && bytes == -2)) ? bytes : -1;
}
struct Usage {
    qint64 used = -1, quota = -1;
    bool hasPercentage() const { return used >= 0 && quota > 0; }
    bool unlimited() const { return quota == -2; }
    double percentage() const { return hasPercentage() ? 100.0 * double(used) / double(quota) : -1; }
    int barValue() const { return hasPercentage() ? qRound(qBound(0.0, percentage() * 10, 1000.0)) : 0; }
    qint64 remaining() const { return used >= 0 && quota >= 0 ? (used >= quota ? 0 : quota-used) : -1; }
};
struct RefreshState {
    qint64 lastAttempt = -1;
    bool pending = false, fresh = false, failed = false;
    bool begin(qint64 now) {
        if (pending || (lastAttempt >= 0 && now-lastAttempt < 30000)) return false;
        lastAttempt = now; pending = true; return true;
    }
    void finish(bool success) { pending = false; fresh = success; failed = !success; }
};
}
#endif
