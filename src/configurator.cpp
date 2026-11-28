#include <glib.h>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTextStream>
#include <QDebug>
#include <QList>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>

#include "utils/utils.h"
#include "utils/file-utils.h"
#include "seafile-applet.h"
#include "ui/init-seafile-dialog.h"

#if defined(Q_OS_WIN32)
#include "utils/registry.h"
#include <shlobj.h>
#include <shlwapi.h>
#endif

#include "configurator.h"
#include "sync-paths.h"


namespace {

#if defined(Q_OS_WIN32)
const char *kVirtualDriveGUID = "F817C393-A76E-435E-B6B1-485844BC9C2E";
const char *kMyComputerNamespacePath =
    "Software\\Microsoft\\Windows\\CurrentVersion"
    "\\Explorer\\MyComputer\\Namespace";
#endif

const char* const kPreconfigureDirectory = "PreconfigureDirectory";

inline QString getPreconfigureDirectory()
{
    return expandVars(expandUser(seafApplet->readPreconfigureEntry(kPreconfigureDirectory).toString()));
}

#if defined(Q_OS_WIN32)
bool restoreIndependentWorktree(const QString& configDir,
                                const QString& dataDir,
                                QString* worktree)
{
    QFile file(QDir(configDir).filePath("worktree.ini"));

    if (!file.exists())
        return false;

    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        seafApplet->warningBox(QObject::tr("Could not read the configured synchronization location."));
        exit(1);
    }

    const QString stored = QString::fromUtf8(file.readAll()).trimmed();
    const QString root = SyncPaths::resolved(stored);

    if (root.isEmpty() || !QFileInfo(stored).isAbsolute() ||
        !QFileInfo(root).isDir() || QDir(root).isRoot() ||
        SyncPaths::overlaps(root, SyncPaths::resolved(dataDir)) ||
        SyncPaths::overlaps(root, SyncPaths::resolved(configDir))) {
        seafApplet->warningBox(QObject::tr("The configured synchronization folder is unavailable or conflicts with internal storage."));
        exit(1);
    }

    *worktree = root;
    return true;
}
#endif

} // namespace


Configurator::Configurator()
    : ccnet_dir_(defaultCcnetDir()),
      first_use_(false)
{
}

void Configurator::checkInit()
{
    if (needInitConfig()) {
        // first time use
        initConfig();
    } else {
        validateExistingConfig();
    }
}

bool Configurator::needInitConfig()
{
    if (QDir(ccnet_dir_).exists()) {
        return false;
    }

    return true;
}

void Configurator::initConfig()
{
    QString path = QDir::toNativeSeparators(ccnet_dir_);
    QDir ccnet_dir(ccnet_dir_);
    if (!ccnet_dir.mkpath(".")) {
        seafApplet->errorAndExit(tr("Error when creating ccnet configuration"));
        return;
    }

    first_use_ = true;
    initSeafile();
}

void Configurator::initSeafile()
{
    QString preconfigure_dir = getPreconfigureDirectory();
    if (!preconfigure_dir.isEmpty()) {
        QDir dir(preconfigure_dir);
        if (!dir.mkpath(".") ||
            !dir.mkpath("Seafile/.seafile-data")) {
            qWarning("[Configurator] unable to create preconfigure directory \"%s\"",
                     preconfigure_dir.toUtf8().data());
            qWarning("[Configurator] exiting from an unrecovable error.");
            seafApplet->warningBox(
                tr("Unable to create preconfigure directory \"%1\"").arg(
                    preconfigure_dir.toUtf8().data()));
            exit(1);
            return;
        }
        first_use_ = true;

        QString seafile_dir = dir.absoluteFilePath("Seafile/.seafile-data");
        onSeafileDirSet(seafile_dir);
        return;
    }
#if defined(Q_OS_WIN32)
    // Initialize private daemon storage without asking the user.
    // Actual library destinations are selected after account login.
    const QString base = QStandardPaths::writableLocation(
        QStandardPaths::GenericDataLocation);

    if (base.isEmpty()) {
        seafApplet->errorAndExit(tr("Could not locate local application storage."));
        return;
    }

    const QString data = SyncPaths::resolved(
        QDir(base).filePath("Seafile/daemon-data"));

    const QString root = SyncPaths::resolved(
        QDir::home().filePath("Seafile"));

    const QString config = SyncPaths::resolved(ccnet_dir_);

    if (data.isEmpty() || root.isEmpty() || config.isEmpty() ||
        SyncPaths::overlaps(root, data) ||
        SyncPaths::overlaps(root, config) ||
        SyncPaths::overlaps(data, config)) {
        seafApplet->errorAndExit(tr("Internal storage locations conflict."));
        return;
    }

    const QString worktreeFile =
        QDir(ccnet_dir_).filePath("worktree.ini");

    if (QFileInfo::exists(worktreeFile) ||
        (QFileInfo(data).isDir() &&
         !QDir(data).entryList(QDir::AllEntries | QDir::Hidden |
                              QDir::System | QDir::NoDotAndDotDot).isEmpty())) {
        seafApplet->errorAndExit(
            tr("Existing Seafile initialization data was detected. Restore the original configuration before continuing."));
        return;
    }

    if (!QDir().mkpath(data) || !QDir().mkpath(root)) {
        seafApplet->errorAndExit(tr("Could not initialize Seafile storage."));
        return;
    }

    QSaveFile worktree(worktreeFile);
    const QByteArray encoded = root.toUtf8();

    if (!worktree.open(QIODevice::WriteOnly) ||
        worktree.write(encoded) != encoded.size() ||
        !worktree.commit()) {
        seafApplet->errorAndExit(tr("Could not save the default synchronization location."));
        return;
    }

    first_use_ = true;
    onSeafileDirSet(data);
    return;
#endif

    InitSeafileDialog dialog;
    connect(&dialog, SIGNAL(seafileDirSet(const QString&)),
            this, SLOT(onSeafileDirSet(const QString&)));

    if (dialog.exec() != QDialog::Accepted) {
        exit(1);
        return;
    }

    first_use_ = true;
}

void Configurator::onSeafileDirSet(const QString& path)
{
    // Write seafile dir to <ccnet dir>/seafile.ini
    QSaveFile seafile_ini(QDir(ccnet_dir_).filePath("seafile.ini"));
    const QByteArray encoded = path.toUtf8();
    if (!seafile_ini.open(QIODevice::WriteOnly) ||
        seafile_ini.write(encoded) != encoded.size() || !seafile_ini.commit()) {
        seafApplet->warningBox(tr("Could not save the synchronization location in %1.").arg(seafile_ini.fileName()));
        exit(1);
    }

    seafile_dir_ = path;

    QDir d(path);

    d.cdUp();
    worktree_ = d.absolutePath();

#if defined(Q_OS_WIN32)
    restoreIndependentWorktree(ccnet_dir_, seafile_dir_, &worktree_);
#endif

    setSeafileDirAttributes();
}

void Configurator::setSeafileDirAttributes()
{
#if defined(Q_OS_WIN32)
    const std::wstring data = QDir::toNativeSeparators(seafile_dir_).toStdWString();
    const DWORD attributes = GetFileAttributesW(data.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES)
        SetFileAttributesW(data.c_str(), attributes | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
#endif
}

void Configurator::validateExistingConfig()
{
    QFile seafile_ini(QDir(ccnet_dir_).filePath("seafile.ini"));
    if (!seafile_ini.exists()) {
        initConfig();
        return;
    }

    if (readSeafileIni(&seafile_dir_) < 0 || !QDir(seafile_dir_).exists()) {
#ifdef Q_OS_WIN
        seafApplet->warningBox(tr("The configured Seafile data folder is unavailable. "
                                 "Reconnect its drive or restore access, then restart Seafile.\n%1")
                                   .arg(QDir::toNativeSeparators(seafile_dir_)));
        exit(1);
#else
        initSeafile();
        return;
#endif
    }

    QDir d(seafile_dir_);
#if !defined(Q_OS_WIN32)
    QString old_client_wt = d.filePath("../seafile/");
    if (QFile(old_client_wt).exists()) {
        // old client
        worktree_ = QFileInfo(old_client_wt).absoluteFilePath();
        return;
    }
#endif

    d.cdUp();
    worktree_ = d.absolutePath();

#if defined(Q_OS_WIN32)
    restoreIndependentWorktree(ccnet_dir_, seafile_dir_, &worktree_);
#endif
}

int Configurator::readSeafileIni(QString *content)
{
    // First try SEAFILE_DATA_DIR
    const char *env = g_getenv("SEAFILE_DATA_DIR");
    if (env) {
        *content = QString::fromUtf8(env);
        return 0;
    }

    QFile seafile_ini(QDir(ccnet_dir_).filePath("seafile.ini"));
    if (!seafile_ini.exists()) {
        return -1;
    }

    if (!seafile_ini.open(QIODevice::ReadOnly | QIODevice::Text)) {
        seafApplet->errorAndExit(tr("failed to read %1").arg(seafile_ini.fileName()));
    }

    QTextStream input(&seafile_ini);
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    input.setEncoding(QStringConverter::Utf8);
#else
    input.setCodec("UTF-8");

#endif
    if (input.atEnd()) {
        return -1;
    }

    *content = input.readLine();

    return content->isEmpty() ? -1 : 0;
}

void Configurator::installCustomUrlHandler()
{
#if defined(Q_OS_WIN32)
    QList<RegElement> list;
    HKEY root = HKEY_CURRENT_USER;

    QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());

    QString cmd = QString("\"%1\" -f ").arg(exe) + " \"%1\"";

    QString classes_seafile = "Software\\Classes\\seafile";

    list.append(RegElement(root, classes_seafile,
                           "", "URL:seafile Protocol"));

    list.append(RegElement(root, classes_seafile,
                           "URL Protocol", ""));

    list.append(RegElement(root, classes_seafile + "\\shell",
                           "", ""));

    list.append(RegElement(root, classes_seafile + "\\shell\\open",
                           "", ""));

    list.append(RegElement(root, classes_seafile + "\\shell\\open\\command",
                           "", cmd));
    for (int i = 0; i < list.size(); i++) {
        RegElement& reg = list[i];
        reg.add();
    }
#endif
}
