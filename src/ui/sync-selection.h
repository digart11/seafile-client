#ifndef SEAFILE_SYNC_SELECTION_H
#define SEAFILE_SYNC_SELECTION_H

#include <limits>
#include <QSet>
#include <QString>

namespace SyncSelection {

inline bool canPreselect(const QString& permission, bool encrypted,
                         bool defaultDestination, bool unique)
{
    return (permission == "rw" || permission == "r") &&
        !encrypted && defaultDestination && unique;
}

inline bool covers(const QString& parent, const QString& path)
{
    return parent == "/" || parent == path || path.startsWith(parent + '/');
}

// An explicitly selected folder includes its direct files and future children.
// Selecting each current child individually is a different operation.
inline void setScope(QSet<QString>& desired, const QString& path, bool checked,
                     const QString& selectedAncestor)
{
    for (auto it = desired.begin(); it != desired.end();) {
        if (covers(path, *it) || (!selectedAncestor.isEmpty() && *it == selectedAncestor))
            it = desired.erase(it);
        else
            ++it;
    }
    if (checked)
        desired.insert(path);
}

struct Estimate {
    qint64 bytes = 0;
    int known = 0;
    int unknown = 0;

    void add(qint64 size)
    {
        if (size < 0 || size > (std::numeric_limits<qint64>::max)() - bytes) {
            ++unknown;
            return;
        }
        bytes += size;
        ++known;
    }
};

} // namespace SyncSelection
#endif
