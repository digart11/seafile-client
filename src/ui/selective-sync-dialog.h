#ifndef SEAFILE_SELECTIVE_SYNC_DIALOG_H
#define SEAFILE_SELECTIVE_SYNC_DIALOG_H

class Account;
class ServerRepo;
class QWidget;

enum class LibrarySyncResult { Cancelled, EntireLibraryQueued, SelectedFoldersQueued };

bool showSelectiveSyncDialog(const Account& account, const ServerRepo& repo, QWidget* parent);
LibrarySyncResult startLibrarySync(const Account& account, const ServerRepo& repo, QWidget* parent);
void showSyncManager(const Account& account, QWidget* parent, const ServerRepo* preferred = nullptr,
                     bool firstLogin = false);

#endif
