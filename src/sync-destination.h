#ifndef SEAFILE_SYNC_DESTINATION_H
#define SEAFILE_SYNC_DESTINATION_H

#include <QString>

namespace SyncDestination {
bool writableDirectory(const QString& path);
bool validateWorktree(const QString& path, const QString& repoId, QString* error);
}

#endif
