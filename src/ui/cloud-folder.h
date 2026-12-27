#ifndef SEAFILE_CLOUD_FOLDER_H
#define SEAFILE_CLOUD_FOLDER_H

#include <QString>
class QWidget;

// Local UI preferences only. Does not relocate repositories or change daemon configuration.
namespace CloudFolder {
QString configuredRoot();
void upgradeManagedDefault();
// False requests a bounded retry. User-owned customizations are final.
bool applyLibraryIcon(const QString& root);
void suppressLibraryIcon(const QString& worktree);
bool validateRoot(const QString& path, QString *error = nullptr);
QString defaultSyncParent();
bool saveInitialParent(const QString& root, QString* error);
bool openInExplorer(const QString& path);
QWidget *createSettingsPage(QWidget *parent);
void configure(QWidget *parent);
}

#endif
