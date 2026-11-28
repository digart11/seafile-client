#if !defined(Q_OS_WIN32)
#include <sys/stat.h>
#endif

#include <QtGlobal>
#include <QtWidgets>
#include <QStandardPaths>
#include <QSaveFile>
#include "utils/utils.h"
#include "seafile-applet.h"
#include "configurator.h"
#include "init-seafile-dialog.h"
#include "sync-destination.h"
#include "sync-paths.h"
#include <vector>

#if defined(Q_OS_WIN32)
#include <ShlObj.h>
#include <shlwapi.h>
#endif

namespace {

#if defined(Q_OS_WIN32)
QString get_largest_drive()
{
    wchar_t drives[MAX_PATH];
    wchar_t *p, *largest_drive;
    ULARGE_INTEGER free_space;
    ULARGE_INTEGER largest_free_space;

    largest_free_space.QuadPart = 0;
    largest_drive = NULL;

    GetLogicalDriveStringsW (sizeof(drives), drives);
    for (p = drives; *p != L'\0'; p += wcslen(p) + 1) {
        /* Skip floppy disk, network drive, etc */
        if (GetDriveTypeW(p) != DRIVE_FIXED)
            continue;

        if (GetDiskFreeSpaceExW (p, &free_space, NULL, NULL)) {
            if (free_space.QuadPart > largest_free_space.QuadPart) {
                largest_free_space.QuadPart = free_space.QuadPart;
                if (largest_drive != NULL) {
                    free (largest_drive);
                }
                largest_drive = wcsdup(p);
            }

        } else {
            qDebug ("failed to GetDiskFreeSpaceEx(), GLE=%lu\n",
                    GetLastError());
        }
    }

    QString ret;
    if (largest_drive) {
        ret = QString::fromStdWString(largest_drive);
        free(largest_drive);
    }

    return ret;
}

QString getSystemDirectory()
{
    std::vector<wchar_t> path;
    path.resize(MAX_PATH);

    UINT len = ::GetSystemDirectoryW(&path[0], MAX_PATH);
    path.resize(len);
    if (len > MAX_PATH) {
        len = ::GetSystemDirectoryW(&path[0], len);
    }
    return QString::fromWCharArray(&path[0], (int)len);
}

inline bool hasSameDrive(const QString& path_a, const QString &path_b)
{
    // to detect drive letter of a file, use QFileInfo::absoluteFilePath
    //                                   (D:\)
    // On Windows this will always begin 'D:/' where D is a drive letter, except
    // for network shares that are not mapped to a drive letter
    // same driver letter?
    if (path_a.length() < 3 || path_b.length() < 3)
        return false;
    if (path_a[0] != path_b[0])
        return false;
    if (path_a[1] != ':' || (path_a[2] != '/' && path_a[2] != '\\') ||
        path_b[1] != ':' || (path_b[2] != '/' && path_b[2] != '\\'))
        return false;
    return true;
}

#endif


} // namespace

InitSeafileDialog::InitSeafileDialog(QWidget *parent)
    : QDialog(parent)
{
    setupUi(this);

    setWindowTitle(tr("%1 Initialization").arg(getBrand()));
    setWindowIcon(QIcon(":/images/seafile.png"));
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);

    connect(mChooseDirBtn, SIGNAL(clicked()), this, SLOT(chooseDir()));
    connect(mOkBtn, SIGNAL(clicked()), this, SLOT(onOkClicked()));
    connect(mCancelBtn, SIGNAL(clicked()), this, SLOT(onCancelClicked()));

    mTitle->setText(tr("Choose %1 folder").arg(getBrand()));
    mCentralText->setTextFormat(Qt::PlainText);
    connect(mDirectory, &QLineEdit::textChanged, this, [this](const QString& value) {
        const QString parent = SyncPaths::resolved(value);
#if defined(Q_OS_WIN32)
        const QString root = parent;
#else
        const QString root = parent.isEmpty() ? QString()
            : (QFileInfo(parent).fileName().compare(getBrand(), Qt::CaseInsensitive) == 0
                ? parent : QDir(parent).filePath(getBrand()));
#endif
        mCentralText->setText(root.isEmpty() ? tr("Choose a folder for your local synchronization root.")
            : tr("Default synchronization folder: %1\nYou can choose a location for each library.")
                .arg(QDir::toNativeSeparators(root)));
    });
    mLogo->setPixmap(QPixmap(":/images/seafile-32.png"));
    mDirectory->setText(QDir::toNativeSeparators(getInitialPath()));

    const QRect screen = getScreenSize(0);
    move(screen.center() - this->rect().center());
}

QString InitSeafileDialog::getInitialPath()
{
#if defined(Q_OS_WIN32)
    QString largest_drive = get_largest_drive();
    QString home_path = QDir::home().absolutePath();
    QString sys_path = getSystemDirectory();
    if (hasSameDrive(largest_drive, sys_path) ||
        hasSameDrive(largest_drive, home_path))
        return QDir(home_path).filePath(getBrand());

    return QDir(largest_drive).filePath(getBrand());
#else
    return QDir::home().path();
#endif
}

void InitSeafileDialog::chooseDir()
{
    QString dir = QFileDialog::getExistingDirectory(this, tr("Please choose a directory"),
                                                    mDirectory->text(),
                                                    QFileDialog::ShowDirsOnly);
    if (dir.isEmpty())
        return;

    mDirectory->setText(QDir::toNativeSeparators(dir));
}

void InitSeafileDialog::onOkClicked()
{
#if defined(Q_OS_WIN32)
    const QString input = mDirectory->text().trimmed();
    const QString root = SyncPaths::resolved(input);

    const QString localData = qEnvironmentVariable("LOCALAPPDATA");
    if (localData.isEmpty() || !QFileInfo(localData).isAbsolute()) {
        seafApplet->warningBox(tr("The Windows local application data folder is unavailable."), this);
        return;
    }

    const QString dataDir = SyncPaths::resolved(
        QDir(localData).filePath("Seafile/seafile-data"));

    const QString configDir = SyncPaths::resolved(
        seafApplet->configurator()->ccnetDir());

    if (input.isEmpty() || !QFileInfo(input).isAbsolute() ||
        root.isEmpty() || QDir(root).isRoot() ||
        dataDir.isEmpty() || configDir.isEmpty() ||
        SyncPaths::overlaps(root, dataDir) ||
        SyncPaths::overlaps(root, configDir) ||
        SyncPaths::overlaps(dataDir, configDir)) {
        seafApplet->warningBox(tr("Choose a dedicated synchronization folder outside the client configuration and data folders."), this);
        return;
    }

    if (SyncPaths::occupied(dataDir)) {
        seafApplet->warningBox(tr("An existing Seafile data directory was detected. Existing internal data will not be overwritten."), this);
        return;
    }

    if (!QDir().mkpath(root) ||
        !SyncDestination::writableDirectory(root)) {
        seafApplet->warningBox(tr("Could not create or access the synchronization folder."), this);
        return;
    }

    if (!QDir().mkpath(QFileInfo(dataDir).absolutePath()) ||
        !QDir().mkdir(dataDir)) {
        seafApplet->warningBox(tr("Could not create the private Seafile data folder."), this);
        return;
    }

    QSaveFile worktreeFile(QDir(configDir).filePath("worktree.ini"));
    const QByteArray encoded = root.toUtf8();

    if (!worktreeFile.open(QIODevice::WriteOnly) ||
        worktreeFile.write(encoded) != encoded.size() ||
        !worktreeFile.commit()) {
        QDir().rmdir(dataDir);
        seafApplet->warningBox(tr("Could not save the synchronization folder."), this);
        return;
    }

    emit seafileDirSet(dataDir);
    accept();
    return;
#else
    const QString path = SyncPaths::resolved(mDirectory->text());
    if (!SyncDestination::writableDirectory(path)) {
        seafApplet->warningBox(tr("Choose an existing folder with permission to read and create files and subfolders."), this);
        return;
    }

    const QString root = QFileInfo(path).fileName().compare(getBrand(), Qt::CaseInsensitive) == 0
        ? path : QDir(path).filePath(getBrand());
    const QFileInfo rootInfo(root);
    QDir syncRoot(root);
    if (SyncPaths::overlaps(root, SyncPaths::resolved(seafApplet->configurator()->ccnetDir())) ||
        rootInfo.isSymLink() ||
        (SyncPaths::occupied(root) && (!rootInfo.isDir() ||
            !SyncPaths::same(root, SyncPaths::resolved(root)) ||
            !syncRoot.isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)))) {
        seafApplet->warningBox(tr("The proposed synchronization folder is occupied or conflicts with client configuration. Choose another parent."), this);
        return;
    }
    if (!rootInfo.isDir() && !QDir(path).mkdir(getBrand())) {
        seafApplet->warningBox(tr("Could not create the synchronization folder."), this);
        return;
    }

#if defined(Q_OS_WIN32)
    const QString dataName = QStringLiteral("seafile-data");
#else
    const QString dataName = QStringLiteral(".seafile-data");
#endif

    if (!SyncDestination::writableDirectory(root) || !syncRoot.mkdir(dataName)) {
        seafApplet->warningBox(tr("Could not create a new Seafile data folder at the selected location."), this);
        return;
    }
    const QString seafile_dir = syncRoot.filePath(dataName);

    // the .seafile-data Directory has set "read" rights for "others".
    // if this Directory is "stolen", an attacker can access all files 
    // which are not in an encrypted file containe.
#if !defined(Q_OS_WIN32)
    int chmod_return_code = chmod(
        toCStr(seafile_dir), S_IRUSR|S_IWUSR|S_IXUSR|S_IRGRP|S_IXGRP);
    if (chmod_return_code < 0) {
        qWarning("Modify the file \"%s\" permission error.",
            toCStr(seafile_dir));
    }
#endif

    emit seafileDirSet(seafile_dir);

    accept();
#endif
}

void InitSeafileDialog::onCancelClicked()
{
    if (seafApplet->yesOrNoBox(
            tr("Initialization is not finished. Really quit?"), this, false)) {
        reject();
    }
}

void InitSeafileDialog::closeEvent(QCloseEvent *event)
{
    if (seafApplet->yesOrNoBox(
            tr("Initialization is not finished. Really quit?"), this, false)) {
        QDialog::closeEvent(event);
        return;
    }
    event->ignore();
}
