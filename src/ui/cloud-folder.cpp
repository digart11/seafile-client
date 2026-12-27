#include "cloud-folder.h"
#include <QtWidgets>
#include <QCryptographicHash>
#include "seafile-applet.h"
#include "configurator.h"
#include "rpc/rpc-client.h"
#include "rpc/local-repo.h"
#include "sync-destination.h"
#include "sync-paths.h"
#ifdef Q_OS_WIN
#include "repo-service.h"
#endif

#ifdef Q_OS_WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include "library-root-icon.h"
#endif

namespace {
const char kRootKey[] = "CloudFolder/defaultRoot";
QString iconKey(const QString& root)
{
    return "CloudFolder/icons/" + QString::fromLatin1(QCryptographicHash::hash(
        root.toCaseFolded().toUtf8(), QCryptographicHash::Sha256).toHex()) + "/";
}
QString iconCache()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/cloud-folder-icons";
}
bool fail(QString *error, const QString& message)
{
    if (error) *error = message;
    return false;
}
bool outsideRepositories(const QString& root, QString *error)
{
    const auto* config = seafApplet->configurator();
    if (SyncPaths::contains(SyncPaths::resolved(config->seafileDir()), root) ||
        SyncPaths::contains(SyncPaths::resolved(config->ccnetDir()), root))
        return fail(error, QObject::tr("Choose a default parent outside Seafile's configuration and data folders."));
    std::vector<LocalRepo> repos;
    if (!seafApplet->rpcClient()->isConnected() || seafApplet->rpcClient()->listLocalRepos(&repos, false) < 0)
        return fail(error, QObject::tr("Connect to the local Seafile daemon before changing the Cloud folder."));
    for (const LocalRepo& repo : repos) {
        if (SyncPaths::contains(SyncPaths::resolved(repo.worktree), root))
            return fail(error, QObject::tr("Choose a parent outside existing synchronized libraries. Existing library locations remain unchanged."));
    }
    return true;
}

#ifdef Q_OS_WIN32
void notifyFolder(const QString& root)
{
    // Explorer refresh only; no shell-extension registration.
    SHChangeNotify(SHCNE_UPDATEITEM | SHCNE_ATTRIBUTES, SHCNF_PATHW,
                   reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(root).utf16()), nullptr);
}
QString libraryIconLockPath(const QString& root)
{
    return iconCache() + "/library-" + QString::fromLatin1(
        QCryptographicHash::hash(root.toCaseFolded().toUtf8(), QCryptographicHash::Sha256).toHex()) + ".lock";
}
QByteArray folderIcon()
{
    QFile approved(QStringLiteral(":/images/library-folder.ico"));
    return approved.open(QIODevice::ReadOnly) ? approved.readAll() : QByteArray();
}
void removeCachedIcon(const QString& path)
{
    const QFileInfo file(path);
    if (file.absolutePath() == QDir(iconCache()).absolutePath() && file.suffix() == "ico" && !file.isSymLink())
        QFile::remove(path);
}
// A pending replacement keeps both old and new byte sequences until the
// atomic desktop.ini replacement is confirmed. Interrupted updates can be
// reconciled without overwriting any third-party changes.
bool reconcileIcon(QSettings& settings, const QString& key, const QString& iniPath, QString *error)
{
    if (!settings.contains(key + "pendingIni")) return true;
    if (QFileInfo(iniPath).isSymLink())
        return fail(error, QObject::tr("desktop.ini is a link. Recovery stopped without changing it."));
    QFile ini(iniPath);
    if (!ini.open(QIODevice::ReadOnly)) return fail(error, QObject::tr("Cannot read desktop.ini to recover an interrupted icon change."));
    const QByteArray bytes = ini.readAll();
    if (bytes != settings.value(key + "pendingIni").toByteArray() && bytes != settings.value(key + "iniBytes").toByteArray())
        return fail(error, QObject::tr("desktop.ini changed outside Seafile. Recovery stopped without overwriting it."));
    // An interruption may have occurred after replacement but before applying
    // Explorer's required attributes. Repair those before retiring either asset.
    const QString iniNative = QDir::toNativeSeparators(iniPath);
    const QString rootNative = QDir::toNativeSeparators(QFileInfo(iniPath).absolutePath());
    const DWORD iniAttributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()));
    const DWORD rootAttributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(rootNative.utf16()));
    if (iniAttributes == INVALID_FILE_ATTRIBUTES || rootAttributes == INVALID_FILE_ATTRIBUTES ||
        !SetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()), iniAttributes | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM) ||
        !SetFileAttributesW(reinterpret_cast<LPCWSTR>(rootNative.utf16()), rootAttributes | FILE_ATTRIBUTE_READONLY))
        return fail(error, QObject::tr("Cannot restore Explorer attributes. Recovery records were retained; retry Apply or Remove."));
    const QString oldIcon = settings.value(key + "iconPath").toString();
    const QString newIcon = settings.value(key + "pendingIcon").toString();
    QString retired;
    if (bytes == settings.value(key + "pendingIni").toByteArray()) {
        settings.setValue(key + "iniBytes", bytes);
        settings.setValue(key + "iconPath", newIcon);
        settings.setValue(key + "customSource", settings.value(key + "pendingSource"));
        retired = oldIcon;
    } else if (bytes == settings.value(key + "iniBytes").toByteArray()) retired = newIcon;
    else return fail(error, QObject::tr("desktop.ini changed outside Seafile. Recovery stopped; no customization was overwritten."));
    settings.remove(key + "pendingIni"); settings.remove(key + "pendingIcon"); settings.remove(key + "pendingSource");
    settings.sync();
    if (settings.status() != QSettings::NoError) return fail(error, QObject::tr("Could not persist icon recovery settings. Retry the operation."));
    removeCachedIcon(retired);
    return true;
}

bool customize(const QString& root, bool install, QString *error, const QString& source = QString(), bool verifiedLibrary = false)
{
    if (!CloudFolder::validateRoot(root, error)) return false;
    const QString canonical = QFileInfo(root).canonicalFilePath();
    if (QDir(canonical).isRoot()) return fail(error, QObject::tr("Customize a folder, not a drive root."));
    const QString key = iconKey(canonical);
    QSettings settings;
    const QString iniPath = QDir(canonical).filePath("desktop.ini");
    if (!reconcileIcon(settings, key, iniPath, error)) return false;
    const QString native = QDir::toNativeSeparators(canonical);
    const QString iniNative = QDir::toNativeSeparators(iniPath);
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if (attributes == INVALID_FILE_ATTRIBUTES) return fail(error, QObject::tr("Cannot read folder attributes."));
    if (!install) {
        if (!settings.contains(key + "iniBytes"))
            return fail(error, QObject::tr("This folder has no Seafile-managed icon to remove."));
        const QByteArray expected = settings.value(key + "iniBytes").toByteArray();
        const QFileInfo info(iniPath);
        if (info.isSymLink()) return fail(error, QObject::tr("desktop.ini is a link; customization was not changed."));
        const bool exists = info.exists();
        if (exists) {
            QFile ini(iniPath);
            if (!ini.open(QIODevice::ReadOnly) || ini.readAll() != expected)
                return fail(error, QObject::tr("Folder customization changed outside Seafile. No files were removed."));
        }
        // Restore the folder attribute before deleting metadata. If this fails,
        // the working icon/INI remains intact and recovery records are retained.
        if (!settings.value(key + "wasReadOnly").toBool() &&
            !SetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()), attributes & ~FILE_ATTRIBUTE_READONLY))
            return fail(error, QObject::tr("Cannot restore the folder attribute. The managed icon was preserved; retry removal."));
        if (exists) {
            const DWORD iniAttributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()));
            if (iniAttributes == INVALID_FILE_ATTRIBUTES ||
                !SetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()), FILE_ATTRIBUTE_NORMAL) ||
                !QFile::remove(iniPath)) {
                if (iniAttributes != INVALID_FILE_ATTRIBUTES)
                    SetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()), iniAttributes);
                SetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()), attributes);
                return fail(error, QObject::tr("Could not remove managed desktop.ini. Recovery settings were retained; retry removal."));
            }
        }
        const QString retired = settings.value(key + "iconPath").toString();
        settings.remove(key.left(key.size()-1));
        settings.sync();
        if (settings.status() != QSettings::NoError)
            return fail(error, QObject::tr("The icon metadata was removed but recovery settings could not be cleared. Retry removal when settings are writable."));
        removeCachedIcon(retired);
        notifyFolder(canonical);
        return true;
    }
    if (!verifiedLibrary && !outsideRepositories(canonical, error)) return false;
    bool replace = false;
    if (QFileInfo::exists(iniPath) || QFileInfo(iniPath).isSymLink()) {
        QFile existing(iniPath);
        if (QFileInfo(iniPath).isSymLink() || !settings.contains(key + "iniBytes") ||
            !existing.open(QIODevice::ReadOnly) || existing.readAll() != settings.value(key + "iniBytes").toByteArray())
            return fail(error, QObject::tr("An unrelated or modified desktop.ini was found. Its customization will not be overwritten."));
        replace = true;
    }
    QByteArray icon;
    if (source.isEmpty()) icon = folderIcon();
    else {
        QFile supplied(source);
        if (!QFileInfo(source).isFile() || supplied.size() > 16*1024*1024 || !supplied.open(QIODevice::ReadOnly))
            return fail(error, QObject::tr("Choose a readable .ico file smaller than 16 MB."));
        icon = supplied.readAll();
        if (icon.size() < 22 || icon.left(4) != QByteArray::fromHex("00000100") || QIcon(source).pixmap(32,32).isNull())
            return fail(error, QObject::tr("The selected file is not a supported Windows ICO image."));
    }
    if (icon.isEmpty()) return fail(error, QObject::tr("Could not read the bundled Seafile folder icon."));
    const QString cache = iconCache();
    if (!QDir().mkpath(cache)) return fail(error, QObject::tr("Cannot access the application icon cache."));
    const QString iconPath = cache + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".ico";
    QSaveFile iconFile(iconPath);
    if (!iconFile.open(QIODevice::WriteOnly) || iconFile.write(icon) != icon.size() || !iconFile.commit())
        return fail(error, QObject::tr("Could not save the folder icon."));
    const QString iniText = "; Seafile Cloud root icon v1\r\n[.ShellClassInfo]\r\nIconResource="
        + QDir::toNativeSeparators(iconPath) + ",0\r\n";
    QByteArray iniBytes;
    QDataStream encoded(&iniBytes, QIODevice::WriteOnly);
    encoded.setByteOrder(QDataStream::LittleEndian);
    encoded << quint16(0xfeff);
    for (QChar c : iniText) encoded << quint16(c.unicode());
    if (replace) {
        settings.setValue(key + "pendingIni", iniBytes);
        settings.setValue(key + "pendingIcon", iconPath);
        settings.setValue(key + "pendingSource", source);
        settings.sync();
        if (settings.status() != QSettings::NoError) {
            removeCachedIcon(iconPath);
            return fail(error, QObject::tr("Cannot save rollback metadata; the previous icon was preserved."));
        }
        const DWORD iniAttributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()));
        if (iniAttributes == INVALID_FILE_ATTRIBUTES || !SetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()), FILE_ATTRIBUTE_NORMAL))
            return fail(error, QObject::tr("Cannot update managed desktop.ini. Retry or remove the Seafile icon."));
        bool committed = false;
        {
            QSaveFile updated(iniPath);
            committed = updated.open(QIODevice::WriteOnly) && updated.write(iniBytes) == iniBytes.size() && updated.commit();
        }
        if (!committed) {
            SetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()), iniAttributes);
            return fail(error, QObject::tr("Icon replacement failed; the previous customization remains. Retry to recover."));
        }
        if (!SetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM) ||
            !SetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()), attributes | FILE_ATTRIBUTE_READONLY))
            return fail(error, QObject::tr("Icon metadata was saved but attributes could not be applied. Retry Apply or Remove to recover."));
        if (!reconcileIcon(settings, key, iniPath, error)) return false;
        notifyFolder(canonical);
        return true;
    }
    // Persist recovery metadata before touching the root. Never replace an existing file.
    settings.setValue(key + "iniBytes", iniBytes);
    settings.setValue(key + "iconPath", iconPath);
    settings.setValue(key + "customSource", source);
    if (!settings.contains(key + "wasReadOnly")) settings.setValue(key + "wasReadOnly", bool(attributes & FILE_ATTRIBUTE_READONLY));
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        QFile::remove(iconPath);
        return fail(error, QObject::tr("Could not save icon recovery settings."));
    }
    QFile ini(iniPath);
    if (!ini.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        QFile::remove(iconPath); settings.remove(key.left(key.size()-1));
        return fail(error, QObject::tr("Could not create desktop.ini without overwriting a file."));
    }
    const bool written = ini.write(iniBytes) == iniBytes.size() && ini.flush();
    ini.close();
    if (!written ||
        !SetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM) ||
        !SetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()), attributes | FILE_ATTRIBUTE_READONLY)) {
        SetFileAttributesW(reinterpret_cast<LPCWSTR>(iniNative.utf16()), FILE_ATTRIBUTE_NORMAL);
        // Keep recovery metadata if rollback cannot remove our file.
        if (QFile::remove(iniPath)) {
            QFile::remove(iconPath); settings.remove(key.left(key.size()-1));
        } else if (!written) {
            QFile partial(iniPath);
            if (partial.open(QIODevice::ReadOnly)) {
                const QByteArray bytes = partial.readAll();
                if (iniBytes.startsWith(bytes)) settings.setValue(key + "iniBytes", bytes);
            }
        }
        return fail(error, QObject::tr("Folder icon customization failed. Retry removal if recovery is needed."));
    }
    notifyFolder(canonical);
    return true;
}
#endif

class CloudFolderPage : public QWidget {
public:
    explicit CloudFolderPage(QWidget *parent) : QWidget(parent)
    {
        auto *layout = new QVBoxLayout(this);
        auto *explanation = new QLabel(tr("Default parent for new library downloads. Each library uses its own subfolder. Existing synchronized folders are never moved. Individual locations and server location policies still apply."));
        explanation->setWordWrap(true);
        layout->addWidget(explanation);
        path_ = new QLineEdit;
        path_->setReadOnly(true);
        path_->setPlaceholderText(tr("Using the original Seafile default"));
        path_->setAccessibleName(tr("Default Cloud parent folder"));
        layout->addWidget(path_);
        auto *choose = new QPushButton(tr("Choose existing Cloud folder..."));
        layout->addWidget(choose);
        auto *clear = new QPushButton(tr("Use original Seafile default"));
        layout->addWidget(clear);
        connect(choose, &QPushButton::clicked, this, [this] {
            const QString selected = QFileDialog::getExistingDirectory(this, tr("Choose default Cloud parent"),
                CloudFolder::defaultSyncParent(), QFileDialog::ShowDirsOnly | QFileDialog::ReadOnly);
            if (selected.isEmpty()) return;
            QString error;
            const QString canonical = SyncPaths::resolved(selected);
            if (!CloudFolder::validateRoot(selected, &error) || !outsideRepositories(canonical, &error)) {
                QMessageBox::warning(this, tr("Cloud folder"), error); return;
            }
            if (SyncPaths::same(canonical, SyncPaths::resolved(CloudFolder::configuredRoot()))) return;
            if (!setConfiguredRoot(canonical, false)) return;
#ifdef Q_OS_WIN32
            const QFileInfo ini(QDir(canonical).filePath("desktop.ini"));
            if (!ini.exists() && !ini.isSymLink()) {
                if (!customize(canonical, true, &error))
                    QMessageBox::warning(this, tr("Cloud folder icon"), tr("The default parent was saved, but its Seafile icon could not be applied: %1").arg(error));
            } else {
                QMessageBox::information(this, tr("Cloud folder icon"), tr("The default parent was saved. Its existing Explorer customization was preserved. Use the icon controls below for Seafile-managed customizations."));
            }
#endif
            refresh();
        });
        connect(clear, &QPushButton::clicked, this, [this] {
            if (!setConfiguredRoot(QString(), true)) return;
            refresh();
        });
#ifdef Q_OS_WIN32
        icon_source_ = new QLabel;
        icon_source_->setWordWrap(true);
        icon_source_->setTextFormat(Qt::PlainText);
        layout->addWidget(icon_source_);

        auto *changeIcon = new QPushButton(tr("Change Icon..."));
        layout->addWidget(changeIcon);

        connect(changeIcon, &QPushButton::clicked, this, [this, changeIcon] {
            QMenu menu(this);
            QAction *useDefault = menu.addAction(tr("Use Seafile default"));
            QAction *chooseCustom = menu.addAction(tr("Choose custom .ico..."));

            QAction *selected = menu.exec(
                changeIcon->mapToGlobal(QPoint(0, changeIcon->height())));

            if (!selected) return;

            QString source;

            if (selected == chooseCustom) {
                source = QFileDialog::getOpenFileName(
                    this, tr("Choose Windows folder icon"),
                    QString(), tr("Windows icons (*.ico)"));

                if (source.isEmpty()) return;

                source = QFileInfo(source).canonicalFilePath();

                if (source.isEmpty() || !QFileInfo(source).isFile()) {
                    QMessageBox::warning(this, tr("Cloud folder icon"),
                        tr("The selected icon is unavailable."));
                    return;
                }
            } else if (selected != useDefault) {
                return;
            }

            QString error;
            if (!customize(CloudFolder::configuredRoot(), true, &error, source))
                QMessageBox::warning(this, tr("Cloud folder icon"), error);

            refresh();
        });
#endif
        auto *note = new QLabel(tr("Only the main Cloud folder icon is customized. Existing synchronized libraries are not moved."));
        note->setWordWrap(true); layout->addWidget(note); layout->addStretch(); refresh();
    }
protected:
    void showEvent(QShowEvent *event) override { refresh(); QWidget::showEvent(event); }
private:
    void refresh()
    {
        const QString root = CloudFolder::configuredRoot();
        path_->setText(QDir::toNativeSeparators(root)); path_->setToolTip(path_->text());
        if (icon_source_) {
            QSettings settings;
            const QString key = iconKey(root);
            const QString source = settings.value(key + "customSource").toString();
            icon_source_->setText(!settings.contains(key + "iconPath") ? tr("Icon: managed by Explorer")
                : source.isEmpty() ? tr("Icon: Seafile-branded default") : tr("Custom icon (cached copy): %1").arg(QDir::toNativeSeparators(source)));
        }
    }
    bool setConfiguredRoot(const QString& nextRoot, bool reset)
    {
        QSettings settings;
        const bool hadOld = settings.contains(kRootKey);
        const QVariant oldValue = settings.value(kRootKey);
        const QString oldRoot = oldValue.toString();

        if (reset ? !hadOld : (hadOld && oldRoot == nextRoot))
            return true;

        // Persist the destination before touching the old icon.
        if (reset) settings.remove(kRootKey);
        else settings.setValue(kRootKey, nextRoot);
        settings.sync();

        auto rollback = [&]() {
            if (hadOld) settings.setValue(kRootKey, oldValue);
            else settings.remove(kRootKey);
            settings.sync();

            if (settings.status() != QSettings::NoError)
                QMessageBox::critical(this, tr("Cloud folder"),
                    tr("Could not restore the previous location setting. "
                       "Check the configured folder before continuing."));
        };

        if (settings.status() != QSettings::NoError) {
            rollback();
            QMessageBox::warning(this, tr("Cloud folder"),
                tr("Could not save the new default location."));
            return false;
        }

        // Remove only a verified Seafile-managed old icon.
        // On failure, restore the previous location setting.
        if (!canChange(oldRoot)) {
            rollback();
            return false;
        }

#ifdef Q_OS_WIN
        RepoService::instance()->refreshExplorerNavigation();
#endif
        return true;
    }
    bool canChange(const QString& root)
    {
        if (!root.isEmpty() && QSettings().contains(iconKey(root) + "iniBytes")) {
            if (!QFileInfo::exists(root))
                return QMessageBox::question(this, tr("Cloud folder"), tr("The old Cloud folder is unavailable. Keep its icon recovery record and choose a different default? Re-select the old folder when it is available to remove its icon.")) == QMessageBox::Yes;
#ifdef Q_OS_WIN32
            QString error;
            if (!customize(root, false, &error)) {
                QMessageBox::warning(this, tr("Cloud folder"), tr("Could not safely restore the old folder before switching: %1").arg(error));
                return false;
            }
            return true;
#else
            return false;
#endif
        }
        return true;
    }
    QLineEdit *path_;
    QLabel *icon_source_ = nullptr;
};
}

void CloudFolder::upgradeManagedDefault()
{
#ifdef Q_OS_WIN32
    // Only the exact legacy default in our per-user cache is eligible.
    // The existing transaction rechecks ownership, containment and INI bytes.
    const auto root=configuredRoot();
    if(root.isEmpty() || !QDir::isAbsolutePath(root))return;
    const QFileInfo folder(root);
    if(!folder.isDir() || folder.isSymLink() || folder.isJunction())return;
    const auto canonical=folder.canonicalFilePath();
    if(canonical.isEmpty() || !SyncPaths::same(root,canonical))return;
    QSettings settings;
    const auto key=iconKey(canonical);
    if(!settings.value(key+"customSource").toString().isEmpty() ||
       settings.contains(key+"pendingIcon") || !settings.contains(key+"iniBytes"))return;
    const QFileInfo cached(settings.value(key+"iconPath").toString());
    if(!cached.isFile() || cached.isSymLink() || cached.suffix().toLower()!="ico" ||
        !SyncPaths::same(cached.canonicalPath(),QFileInfo(iconCache()).canonicalFilePath()))return;
    QFile previous(":/images/sea.ico"), existing(cached.absoluteFilePath());
    if(!previous.open(QIODevice::ReadOnly) || !existing.open(QIODevice::ReadOnly) ||
       existing.size()!=previous.size() || existing.readAll()!=previous.readAll())return;
    existing.close();
    if(!QFileInfo::exists(QDir(canonical).filePath("desktop.ini")))return;
    QString error;
    if(!customize(canonical,true,&error)) qWarning("Kept previous Cloud icon. Automatic upgrade unavailable.");
#endif
}

bool CloudFolder::applyLibraryIcon(const QString& root)
{
#ifdef Q_OS_WIN32
    const QString native = QDir::toNativeSeparators(root);
    if (root.isEmpty() || !QDir::isAbsolutePath(root)) return true;
    const DWORD attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if (attrs == INVALID_FILE_ATTRIBUTES) return false;
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
    const QString canonical = QFileInfo(root).canonicalFilePath();
    if (canonical.isEmpty()) return false;
    if (QDir(canonical).isRoot()) return true;

    const QString key = iconKey(canonical);
    const QString iniPath = QDir(canonical).filePath("desktop.ini");
    QSettings settings;
    QString error;
    // Finish any prior cached-icon transaction only after validating the
    // replacement. The normal path validates the installed asset once in apply().
    if (!validateRoot(canonical, &error) ||
        (settings.contains(key + "pendingIni") &&
         (!LibraryRootIcon::installedIconWorks(&error) || !reconcileIcon(settings, key, iniPath, &error)))) {
        qWarning("Could not recover Seafile library icon: %s", qPrintable(error));
        return false;
    }
    if (!QDir().mkpath(iconCache())) return false;
    const QString lockPath = libraryIconLockPath(canonical);
    bool changed = false, preserved = false;
    if (!LibraryRootIcon::apply(canonical, settings, key, lockPath, &changed, &error, &preserved)) {
        if (!preserved) qWarning("Could not apply Seafile library icon: %s", qPrintable(error));
        return preserved;
    }
    if (changed) notifyFolder(canonical);
#else
    Q_UNUSED(root);
#endif
    return true;
}

void CloudFolder::suppressLibraryIcon(const QString& worktree)
{
#ifdef Q_OS_WIN
    const QString supplied = QDir::toNativeSeparators(worktree);
    const DWORD suppliedAttrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(supplied.utf16()));
    if (suppliedAttrs == INVALID_FILE_ATTRIBUTES || (suppliedAttrs & FILE_ATTRIBUTE_REPARSE_POINT)) return;
    const QString root = SyncPaths::resolved(worktree);
    if (root.isEmpty() || !QFileInfo(root).isDir())
        return;
    const QString key = iconKey(root);
    QSettings settings;
    if (!settings.value(key + "customSource").toString().isEmpty() ||
        !settings.contains(key + "wasReadOnly") || settings.value(key + "wasReadOnly").toBool())
        return;
    QLockFile lock(libraryIconLockPath(root));
    if (!lock.tryLock(0))
        return;
    settings.sync();
    if (settings.status() != QSettings::NoError || settings.value(key + "wasReadOnly", true).toBool() ||
        settings.contains(key + "libraryPending") || settings.contains(key + "libraryInstalledPending") ||
        settings.contains(key + "pendingIni"))
        return;

    const QString native = QDir::toNativeSeparators(root);
    const DWORD attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_READONLY) ||
        (attrs & (FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_REPARSE_POINT)))
        return;
    const QByteArray saved = settings.value(key + "iniBytes").toByteArray();
    QByteArray current;
    bool exists = false;
    const QString ini = QDir::toNativeSeparators(QDir(root).filePath("desktop.ini"));
    if (saved.isEmpty() || saved != LibraryRootIcon::iconIni({}, settings.value(key + "iconPath").toString()) ||
        !LibraryRootIcon::read(ini, &current, &exists, nullptr) || !exists || current != saved)
        return;

    // Revert only the app-added folder attribute. The INI and synced contents stay intact.
    if (SetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()), attrs & ~FILE_ATTRIBUTE_READONLY))
        notifyFolder(root);
#else
    Q_UNUSED(worktree);
#endif
}
QString CloudFolder::configuredRoot() { return QSettings().value(kRootKey).toString(); }
bool CloudFolder::validateRoot(const QString& path, QString *error)
{
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isAbsolute() || !info.exists() || !info.isDir())
        return fail(error, QObject::tr("Select an existing absolute local folder."));
    const QString canonical = SyncPaths::resolved(path);
    if (canonical.isEmpty())
        return fail(error, QObject::tr("Select an existing absolute local folder."));
    if (QDir(canonical).isRoot())
        return fail(error, QObject::tr("Choose a folder below the drive root."));
#ifdef Q_OS_WIN32
    const QString native = QDir::toNativeSeparators(canonical);
    wchar_t volume[MAX_PATH];
    if (!GetVolumePathNameW(reinterpret_cast<LPCWSTR>(native.utf16()), volume, MAX_PATH))
        return fail(error, QObject::tr("Cannot determine the folder's local drive."));
    const UINT drive = GetDriveTypeW(volume);
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE)
        return fail(error, QObject::tr("Choose a writable local fixed or removable drive."));
#endif
    return SyncDestination::writableDirectory(canonical) ||
        fail(error, QObject::tr("The folder must allow reading and creating files and subfolders."));
}
QString CloudFolder::defaultSyncParent()
{
    const QString root = configuredRoot();
    return root.isEmpty() ? seafApplet->configurator()->worktreeDir() : root;
}
bool CloudFolder::saveInitialParent(const QString& root, QString* error)
{
    // The native private data and worktree.ini paths are independent of
    // this UI default. Never move them or overwrite an existing preference.
    QSettings settings;
    if (!seafApplet->configurator()->firstUse() || settings.contains(kRootKey) ||
        SyncPaths::same(root, SyncPaths::resolved(defaultSyncParent())))
        return true;
    if (!validateRoot(root, error) || !outsideRepositories(root, error))
        return false;
    settings.setValue(kRootKey, root);
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return fail(error, QObject::tr("Could not save the main synchronization folder."));
#ifdef Q_OS_WIN
    RepoService::instance()->refreshExplorerNavigation();
#endif
    return true;
}

bool CloudFolder::openInExplorer(const QString& path)
{
#ifdef Q_OS_WIN32
    wchar_t windows[MAX_PATH];
    const UINT length = GetWindowsDirectoryW(windows, MAX_PATH);
    if (!length || length >= MAX_PATH) return false;
    const QString explorer = QDir(QString::fromWCharArray(windows)).filePath("explorer.exe");
    return QProcess::startDetached(explorer, QStringList{QDir::toNativeSeparators(path)});
#else
    return QDesktopServices::openUrl(QUrl::fromLocalFile(path));
#endif
}
QWidget *CloudFolder::createSettingsPage(QWidget *parent) { return new CloudFolderPage(parent); }
void CloudFolder::configure(QWidget *parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("Cloud folder"));
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(createSettingsPage(&dialog));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons); dialog.exec();
}
