#ifndef SEAFILE_SELECTIVE_OVERLAY_H
#define SEAFILE_SELECTIVE_OVERLAY_H

#include <QCryptographicHash>
#include <QMap>
#include <QStringList>

#include "sync-paths.h"

namespace SelectiveOverlay {

inline constexpr auto idPrefix = "selective-overlay:";
inline constexpr auto protocol = "selective-overlay-v1";

// This order is also the precedence when selected jobs disagree.
enum class Status { Disconnected, Synced, Waiting, Paused, Syncing, Offline, Error };

struct Root {
    QString id;
    QString path;
    QString parentId;
    QString account;
    QMap<QString, QString> children; // Child repository ID to its expected local path.

    bool operator==(const Root& other) const
    {
        return id == other.id && path == other.path && parentId == other.parentId &&
            account == other.account && children == other.children;
    }
};

inline QString accountKey(const QByteArray& url, const QByteArray& user)
{
    return QString::fromLatin1(QCryptographicHash::hash(url + '\n' + user, QCryptographicHash::Sha256).toHex());
}

inline QString rootId(const QString& account, const QString& parentId, const QString& path)
{
    const QByteArray data = (account + '\n' + parentId + '\n' + path.toCaseFolded()).toUtf8();
    return idPrefix + QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

inline QString routeId(const QString& path)
{
    const QByteArray data = path.toCaseFolded().toUtf8();
    return idPrefix + QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

inline QString absolutePath(const QString& path)
{
    const QString portable = QDir::fromNativeSeparators(path);
    return QDir::isAbsolutePath(portable) && !portable.startsWith(':') ? QDir::cleanPath(portable) : QString();
}

inline QString childPath(const QString& root, const QString& relative)
{
    if (root.isEmpty() || !relative.startsWith('/'))
        return {};
    const QString path = absolutePath(QDir(root).filePath(relative.mid(1)));
    return SyncPaths::contains(root, path) && !SyncPaths::same(root, path) ? path : QString();
}

inline bool matchesWorktree(const QString& expected, const QString& worktree)
{
    return SyncPaths::same(expected, absolutePath(worktree));
}

inline bool acceptsStatusRequest(const QString& relative, bool directory)
{
    return directory && relative.isEmpty();
}

inline Status aggregate(Status first, Status second)
{
    return qMax(first, second);
}

inline Status applyAvailability(Status status, bool available)
{
    return available || status == Status::Disconnected ? status : aggregate(status, Status::Offline);
}

inline QString ipcStatus(Status status)
{
    switch (status) {
    case Status::Synced: return QStringLiteral("synced");
    case Status::Syncing: return QStringLiteral("syncing");
    case Status::Paused: return QStringLiteral("paused");
    case Status::Offline: return QStringLiteral("cloud");
    case Status::Error: return QStringLiteral("error");
    case Status::Waiting:
    case Status::Disconnected: return QStringLiteral("none");
    }
    return QStringLiteral("none");
}

}

#endif
