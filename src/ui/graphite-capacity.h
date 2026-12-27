#pragma once
#include <QtCore>
#include "account-storage.h"

namespace GraphiteCapacity {
struct Volume {
    qint64 total = -1, used = -1, available = -1;
    QDateTime time;
    bool valid() const { return total > 0; }
};
inline Volume readVolume(const QByteArray &bytes,const QString &host,const QDateTime &now)
{
    if (host.isEmpty() || bytes.size()>4096) return {};
    const auto o = QJsonDocument::fromJson(bytes).object();
    if(o.value("host").toString().compare(host,Qt::CaseInsensitive)!=0) return {};
    const auto stamp=o.value("sampled_at").toString();
    if(!stamp.endsWith("Z"))return {};
    const QDateTime t=QDateTime::fromString(stamp,Qt::ISODate);
    if(!t.isValid() || t>now || t.secsTo(now)>3600)return {};
    // Accept decimal strings or lossless, nonnegative JSON integers.
    auto count=[&](const QString &key)->qint64 {
        const auto value=o.value(key);
        if(value.isDouble())return value.toInteger(-1);
        return AccountStorage::byteCount(value.toVariant());
    };
    const auto total=count("total_bytes"),used=count("used_bytes"),available=count("available_bytes");
    if(total<=0||used<0||used>total||available<0||available>total-used)return {};
    return {total,used,available,t};
}
inline AccountStorage::Usage select(const AccountStorage::Usage &reported,qint64 budget,bool forceManual)
{
    return {reported.used,budget>0 && (forceManual || reported.quota<0) ? budget : reported.quota};
}
}
