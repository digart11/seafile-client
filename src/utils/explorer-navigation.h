#ifndef SEAFILE_EXPLORER_NAVIGATION_H
#define SEAFILE_EXPLORER_NAVIGATION_H

#include <QList>
#include <QString>
#include <QStringList>
#include <QUuid>

namespace ExplorerNavigation {

struct Library {
    QString id;
    QString name;
    QString worktree;
    bool available = true;
    QStringList previousIds;
};

struct Entry {
    QUuid id;
    QString label;
    QString target;
};

Entry plan(const QString& root, const QList<Library>& libraries, QString& selectedId);
QString selectedLibrary();
bool setSelectedLibrary(const QString& id);
bool isEnabled();
bool synchronize(const QString& root, const QList<Library>& libraries, const QString& iconPath);
bool setEnabled(bool enabled);

// Register or remove one namespace object. Disposable tests use their own IDs.
bool registerEntry(const Entry& entry, const QString& iconPath);
bool unregisterEntry(const QUuid& id);

}

#endif
