#include "explorer-navigation.h"

#include <QSettings>
#include <windows.h>
#include <shlobj.h>

#include "sync-paths.h"

namespace {
const QUuid kRootId(QStringLiteral("{8F44E133-EDAB-45A0-B328-61E67467B5B2}"));
const QString kClasses = QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes\\CLSID");
const QString kExplorer = QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer");
const QString kState = QStringLiteral("HKEY_CURRENT_USER\\Software\\digART\\SeafileExplorer");
const auto kView = QSettings::Registry64Format;
const QString kTracked = QStringLiteral("Entries");
const QString kEnabled = QStringLiteral("Enabled");
const QString kSelected = QStringLiteral("ExplorerIntegration/SelectedLibrary");
const QString kPublished = QStringLiteral("PublishedLibrary");

class RegistrationLock
{
public:
    RegistrationLock()
        : handle_(CreateMutexW(nullptr, FALSE, L"Local\\digART.SeafileExplorer.8F44E133"))
    {
        if (handle_) {
            const DWORD status = WaitForSingleObject(handle_, 2500);
            locked_ = status == WAIT_OBJECT_0 || status == WAIT_ABANDONED;
        }
    }

    ~RegistrationLock()
    {
        if (locked_)
            ReleaseMutex(handle_);
        if (handle_)
            CloseHandle(handle_);
    }

    bool locked() const { return locked_; }

private:
    Q_DISABLE_COPY(RegistrationLock)
    HANDLE handle_;
    bool locked_ = false;
};

void notifyExplorer()
{
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

bool saveValues(QSettings& key, const QList<QPair<QString, QVariant>>& values, bool* changed)
{
    for (const auto& value : values) {
        if (key.value(value.first) != value.second) {
            key.setValue(value.first, value.second);
            *changed = true;
        }
    }
    return key.status() == QSettings::NoError;
}

QString systemShell()
{
    wchar_t path[MAX_PATH];
    const auto length = GetSystemDirectoryW(path, MAX_PATH);
    if (!length || length >= MAX_PATH)
        return {};
    return QString::fromWCharArray(path, length) + QStringLiteral("\\shell32.dll");
}
}

ExplorerNavigation::Entry ExplorerNavigation::plan(const QString& root, const QList<Library>& libraries,
                                                   QString& selectedId)
{
    Entry entry{kRootId, QStringLiteral("Seafile"), {}};
    const Library* candidate = nullptr;
    for (const Library& library : libraries) {
        if (library.id.isEmpty() || (!selectedId.isEmpty() && selectedId != library.id &&
                                     !library.previousIds.contains(selectedId)) ||
            !library.available || !QFileInfo(library.worktree).isDir())
            continue;
        if (!candidate || library.id < candidate->id)
            candidate = &library;
    }
    if (candidate) {
        entry.target = SyncPaths::resolved(candidate->worktree);
        if (!entry.target.isEmpty())
            selectedId = candidate->id;
    } else if (selectedId.isEmpty() && QFileInfo(root).isDir()) {
        entry.target = SyncPaths::resolved(root);
    }
    return entry;
}

QString ExplorerNavigation::selectedLibrary()
{
    return QSettings().value(kSelected).toString();
}

bool ExplorerNavigation::setSelectedLibrary(const QString& id)
{
    QSettings settings;
    settings.setValue(kSelected, id);
    settings.sync();
    return settings.status() == QSettings::NoError;
}

bool ExplorerNavigation::isEnabled()
{
    return QSettings(kState, kView).value(kEnabled, true).toBool();
}

bool ExplorerNavigation::registerEntry(const Entry& entry, const QString& iconPath)
{
    const QString shell = systemShell();
    if (entry.id.isNull() || entry.label.isEmpty() || !QDir::isAbsolutePath(entry.target) ||
        !QFileInfo(entry.target).isDir() || !QDir::isAbsolutePath(iconPath) ||
        !QFileInfo(iconPath).isFile() || shell.isEmpty())
        return false;

    const QString id = entry.id.toString().toUpper();
    QSettings clsid(kClasses + '\\' + id, kView);
    QSettings hidden(kExplorer + QStringLiteral("\\HideDesktopIcons\\NewStartPanel"), kView);
    QSettings desktop(kExplorer + QStringLiteral("\\Desktop\\NameSpace\\") + id, kView);
    bool changed = false;

    // The Windows shell hosts a regular filesystem folder instance.
    if (!saveValues(clsid, {
            {".", entry.label},
            {"System.IsPinnedToNameSpaceTree", 1},
            {"SortOrderIndex", 0x42},
            {"DefaultIcon/.", QStringLiteral("\"%1\",0").arg(QDir::toNativeSeparators(iconPath))},
            {"InProcServer32/.", shell},
            {"Instance/CLSID", QStringLiteral("{0E5AAE11-A475-4C5B-AB00-C66DE400274E}")},
            {"Instance/InitPropertyBag/Attributes", 0x11},
            {"Instance/InitPropertyBag/TargetFolderPath", QDir::toNativeSeparators(entry.target)},
            {"ShellFolder/FolderValueFlags", 0x28},
            {"ShellFolder/Attributes", qint32(0xF080004Du)}
        }, &changed) || !saveValues(hidden, {{id, 1}}, &changed) ||
        !saveValues(desktop, {{".", entry.label}}, &changed))
        return false;
    if (changed)
        notifyExplorer();
    return true;
}

bool ExplorerNavigation::unregisterEntry(const QUuid& uuid)
{
    if (uuid.isNull())
        return false;
    const QString id = uuid.toString().toUpper();
    QSettings classes(kClasses, kView);
    QSettings desktop(kExplorer + QStringLiteral("\\Desktop\\NameSpace"), kView);
    QSettings hidden(kExplorer + QStringLiteral("\\HideDesktopIcons\\NewStartPanel"), kView);
    // Remove the published item first. Leave shared parent keys and values.
    const bool published = desktop.childGroups().contains(id, Qt::CaseInsensitive);
    desktop.remove(id);
    if (desktop.status() != QSettings::NoError)
        return false;
    classes.remove(id);
    hidden.remove(id);
    if (published)
        notifyExplorer();
    return classes.status() == QSettings::NoError && hidden.status() == QSettings::NoError;
}

bool ExplorerNavigation::synchronize(const QString& root, const QList<Library>& libraries, const QString& iconPath)
{
    const RegistrationLock lock;
    if (!lock.locked())
        return false;
    QSettings state(kState, kView);
    if (!state.value(kEnabled, true).toBool())
        return true;
    const QStringList previous = state.value(kTracked).toStringList();
    const QStringList tracked{kRootId.toString()};
    for (const QString& id : previous) {
        const QUuid uuid(id);
        if (!uuid.isNull() && uuid != kRootId && !unregisterEntry(uuid))
            return false;
    }
    if (previous != tracked) {
        state.setValue(kTracked, tracked);
        if (state.status() != QSettings::NoError)
            return false;
    }
    const QString savedId = selectedLibrary();
    QString selectedId = savedId;
    const Entry entry = plan(root, libraries, selectedId);
    const QString publishedId = state.value(kPublished).toString();
    if (entry.target.isEmpty()) {
        // Keep the selected library's last registration while its drive is offline.
        // A previous library's registration must never stand in for a new selection.
        return selectedId == publishedId || unregisterEntry(kRootId);
    }
    if (selectedId != savedId && !setSelectedLibrary(selectedId))
        return false;
    if (!registerEntry(entry, iconPath))
        return false;
    if (selectedId != publishedId)
        state.setValue(kPublished, selectedId);
    return state.status() == QSettings::NoError;
}

bool ExplorerNavigation::setEnabled(bool enabled)
{
    const RegistrationLock lock;
    if (!lock.locked())
        return false;
    QSettings state(kState, kView);
    state.setValue(kEnabled, enabled);
    if (state.status() != QSettings::NoError)
        return false;
    if (enabled)
        return true;

    QStringList tracked = state.value(kTracked).toStringList();
    if (!tracked.contains(kRootId.toString()))
        tracked.append(kRootId.toString());
    bool removed = true;
    for (const QString& id : tracked) {
        if (!unregisterEntry(QUuid(id)))
            removed = false;
    }
    if (removed) {
        state.remove(kTracked);
        state.remove(kPublished);
    }
    return removed && state.status() == QSettings::NoError;
}
